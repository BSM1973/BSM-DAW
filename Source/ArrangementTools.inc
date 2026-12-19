// Shared arrangement transactions. Buffers are retained by shared ownership;
// undo never writes to a source file or to a published audio buffer.
using AudioClip = AudioEngine::AudioClipMetadata;
using AudioKey = std::pair<int,juce::String>;
static juce::Colour permanentGroupColour(int index){
    static constexpr juce::uint32 colours[]={
        0xff4587df,0xff48cbd6,0xff55bd80,0xffe3c64d,0xffef9b4b,0xffe85f62,0xffa580e8,0xffe27db3,
        0xff28599b,0xff237a8f,0xff26764b,0xff9b8135,0xffad5c29,0xffa33342,0xff6744ad,0xffa23e82,
        0xff82b9ff,0xff8ce6ee,0xff9be5b5,0xfff8e69b,0xffffc491,0xffffa1a5,0xffc8b0f5,0xfff5b2d8,
        0xff526f8f,0xff4e8d91,0xff628e77,0xff9d986a,0xffa98b77,0xffae7980,0xff827598,0xffa67e9e};
    return juce::Colour(colours[std::clamp(index,0,31)]);
}
static juce::StringArray permanentColourNames(){
    juce::StringArray names;
    const char* base[]={"Bleu","Cyan","Vert","Jaune","Orange","Rouge","Violet","Rose"};
    for(int i=0;i<32;++i)names.add(juce::String(base[i%8])+juce::String::fromUTF8(i<8?"":i<16?" foncé":i<24?" clair":" désaturé"));
    return names;
}
struct GroupMacro {
    juce::String name;
    int colour=0;
    double value=.5;
    double stateA=-1.,stateB=-1.; // -1 means not captured
    int midiChannel=0,midiCC=-1,response=0,midiRelativeFormat=0;
    bool midiRelative=false;
    bool gain=false,pan=false,invertGain=false,invertPan=false;
    double gainMin=-60.,gainMax=12.,panMin=-100.,panMax=100.;
    bool valid()const{
        return name.length()<=32&&colour>=0&&colour<=31&&std::isfinite(value)&&value>=0.&&value<=1.&&
            validSnapshot(stateA)&&validSnapshot(stateB)&&response>=0&&response<=4&&midiRelativeFormat>=0&&midiRelativeFormat<=1&&
            ((midiChannel==0&&midiCC==-1)||(midiChannel>=1&&midiChannel<=16&&midiCC>=0&&midiCC<=127))&&
            std::isfinite(gainMin)&&std::isfinite(gainMax)&&gainMin>=-60.&&gainMax<=12.&&gainMin<=gainMax&&
            std::isfinite(panMin)&&std::isfinite(panMax)&&panMin>=-100.&&panMax<=100.&&panMin<=panMax;
    }
    static bool validSnapshot(double v){return v==-1.||(std::isfinite(v)&&v>=0.&&v<=1.);}
    bool gainChanged(const GroupMacro& old)const{
        return gain&&(!old.gain||value!=old.value||gainMin!=old.gainMin||gainMax!=old.gainMax||invertGain!=old.invertGain||response!=old.response);
    }
    bool panChanged(const GroupMacro& old)const{
        return pan&&(!old.pan||value!=old.value||panMin!=old.panMin||panMax!=old.panMax||invertPan!=old.invertPan||response!=old.response);
    }
    double responseValue(bool inverted)const{
        const double x=inverted?1.-value:value;
        switch(response){case 1:return x*x;case 2:return x*x*(3.-2.*x);
            case 3:return std::expm1(4.*x)/std::expm1(4.);
            case 4:return std::log1p(std::expm1(4.)*x)/4.;default:return x;}
    }
    double gainDb()const{return gainMin+(gainMax-gainMin)*responseValue(invertGain);}
    double panPercent()const{return panMin+(panMax-panMin)*responseValue(invertPan);}
    bool isDefault()const{return name.isEmpty()&&colour==0&&value==.5&&stateA==-1.&&stateB==-1.&&midiChannel==0&&midiCC==-1&&!midiRelative&&midiRelativeFormat==0&&response==0&&!gain&&!pan&&!invertGain&&!invertPan&&gainMin==-60.&&gainMax==12.&&panMin==-100.&&panMax==100.;}
};
using GroupMacros=std::array<GroupMacro,8>;
static double groupMacroMidiValue(const GroupMacro& m,std::uint64_t word,std::uint64_t old){
    if(!m.midiRelative)return (double)(word&127)/127.;
    const auto delta=static_cast<std::uint32_t>(word>>7)-static_cast<std::uint32_t>(old>>7);
    const auto signedDelta=delta<=0x7fffffffU?(std::int64_t)delta:(std::int64_t)delta-4294967296LL;
    return juce::jlimit(0.,1.,m.value+(double)signedDelta/127.);
}
struct PermanentClipGroup {
    juce::String name;
    int colour=0;
    bool locked=false;
    bool container=false;
    juce::String parent;
    std::set<juce::String> members;
    GroupMacros macros;
};
std::map<juce::String,PermanentClipGroup> permanentGroups;
std::map<juce::String,juce::String> memberGroups;
struct GroupMacroMidiRoute {juce::String group;size_t slot=0;int format=0;bool relative=false,conflict=false;std::uint64_t last=0;};
std::map<int,GroupMacroMidiRoute> groupMacroMidiRoutes;
bool groupingSuspended=false;
std::set<juce::String> auditionGroups;
bool isolationMode=false;
static juce::String audioGroupKey(const juce::String& id){return "audio:"+id;}
static juce::String midiGroupKey(int id){return "midi:"+juce::String(id);}
void rebuildGroupMacroMidiRoutes(){
    std::map<int,GroupMacroMidiRoute> next;
    for(const auto& group:permanentGroups)for(size_t i=0;i<group.second.macros.size();++i){
        const auto& m=group.second.macros[i];if(!m.valid()||m.midiCC<0)continue;
        const int key=(m.midiChannel-1)*128+m.midiCC;
        const int format=m.midiRelative?m.midiRelativeFormat:0;
        const auto old=groupMacroMidiRoutes.find(key);
        const auto word=old!=groupMacroMidiRoutes.end()&&old->second.group==group.first&&old->second.slot==i&&old->second.format==format&&old->second.relative==m.midiRelative&&!old->second.conflict
            ?old->second.last:owner.audioEngine.getGroupMacroCCWord(m.midiChannel,m.midiCC,format);
        auto inserted=next.emplace(key,GroupMacroMidiRoute{group.first,i,format,m.midiRelative,false,word});
        if(!inserted.second)inserted.first->second.conflict=true;
    }
    groupMacroMidiRoutes.swap(next);
}
bool groupMacroCCAvailable(const juce::String& id,int channel,int cc)const{
    for(const auto& group:permanentGroups)if(group.first!=id)for(const auto& m:group.second.macros)
        if(m.midiCC==cc&&m.midiChannel==channel)return false;
    return true;
}
void rebuildGroupIndex(){
    rebuildGroupMacroMidiRoutes();memberGroups.clear();
    for(const auto& g:permanentGroups)for(const auto& k:g.second.members)memberGroups[k]=g.first;
}
juce::String groupFor(const juce::String& key)const{
    const auto it=memberGroups.find(key);return it==memberGroups.end()?juce::String{}:it->second;
}
// A forest: one parent per group, one direct group per clip.
juce::String groupRoot(juce::String id)const{
    for(int depth=0;depth<64;++depth){
        const auto it=permanentGroups.find(id);if(it==permanentGroups.end())return {};
        if(it->second.parent.isEmpty())return id;
        id=it->second.parent;
    }
    return {};
}
bool validGroupParent(const juce::String& child,juce::String parent)const{
    if(!permanentGroups.count(child))return false;
    if(parent.isEmpty())return true;
    for(int depth=0;depth<63;++depth){
        if(parent==child)return false;
        const auto it=permanentGroups.find(parent);if(it==permanentGroups.end())return false;
        parent=it->second.parent;if(parent.isEmpty())return true;
    }
    return false;
}
bool groupLocked(juce::String id)const{
    for(int depth=0;id.isNotEmpty()&&depth<64;++depth){
        const auto it=permanentGroups.find(id);if(it==permanentGroups.end())return false;
        if(it->second.locked)return true;
        id=it->second.parent;
    }
    return id.isNotEmpty();
}
bool lockedMember(const juce::String& key)const{
    if(groupLocked(groupFor(key)))return true;
    if(!owner.trackFolders.hasLocks()||key.isEmpty())return false;
    if(key.startsWith("midi:"))
    {
        const int id=key.fromFirstOccurrenceOf(":",false,false).getIntValue();
        for(const auto& clip:midiClips)if(clip.id==id)return owner.trackFolders.isTrackLocked({1,clip.trackLane});
        for(const auto& clip:instrumentClips)if(clip.id==id)return owner.trackFolders.isTrackLocked({2,clip.trackLane});
    }
    else if(key.startsWith("audio:"))
    {
        const auto id=key.fromFirstOccurrenceOf(":",false,false);
        for(int lane=0;lane<owner.getAudioTrackCount();++lane)
            if(owner.trackFolders.isTrackLocked({0,lane}))
                for(const auto& clip:owner.audioEngine.getArrangementAudioClips(lane))if(clip.id==id)return true;
    }
    return false;
}
std::set<juce::String> groupDescendants(const std::set<juce::String>& roots)const{
    std::map<juce::String,std::vector<juce::String>> children;
    for(const auto& entry:permanentGroups)if(entry.second.parent.isNotEmpty())children[entry.second.parent].push_back(entry.first);
    std::set<juce::String> result;std::vector<juce::String> stack(roots.begin(),roots.end());
    while(!stack.empty()){
        auto id=stack.back();stack.pop_back();
        if(!permanentGroups.count(id)||!result.insert(id).second)continue;
        const auto it=children.find(id);if(it!=children.end())stack.insert(stack.end(),it->second.begin(),it->second.end());
    }
    return result;
}
std::set<juce::String> hierarchicalMembers(const std::set<juce::String>& ids)const{
    std::set<juce::String> result;
    for(const auto& id:groupDescendants(ids)){const auto& m=permanentGroups.at(id).members;result.insert(m.begin(),m.end());}
    return result;
}
void clearGroupAudition(){
    if(!auditionGroups.empty()||owner.audioEngine.getGroupAudition()){
        auditionGroups.clear();isolationMode=false;owner.audioEngine.setGroupAudition({});
        owner.repaint();repaint();
    }
}
bool setGroupAudition(const juce::String& id,bool isolate){
    if(pendingEdit||!permanentGroups.count(id))return false;
    const auto members=hierarchicalMembers({id});
    if(members.empty())return false;
    auto next=auditionGroups;
    if(isolate){
        if(isolationMode&&next.size()==1&&next.count(id)){clearGroupAudition();return true;}
        next={id};
    }else{
        if(isolationMode)next.clear();
        if(!next.erase(id))next.insert(id);
    }
    if(next.empty()){clearGroupAudition();return true;}
    auto mask=std::make_shared<AudioEngine::GroupAuditionMask>();
    const auto keys=hierarchicalMembers(next);
    for(const auto& key:keys)if(key.startsWith("audio:"))mask->audioIds.insert(key.substring(6));
    for(const auto& clip:instrumentClips)if(keys.count(midiGroupKey(clip.id)))mask->instrumentIds.insert(clip.id);
    // MIDI-only lanes have no native instrument playback in this engine.
    if(mask->audioIds.empty()&&mask->instrumentIds.empty())return false;
    auditionGroups=std::move(next);isolationMode=isolate;
    owner.audioEngine.setGroupAudition(std::move(mask));owner.repaint();repaint();return true;
}
bool subtreeLocked(const juce::String& id)const{
    if(groupLocked(id))return true;
    for(const auto& child:groupDescendants({id}))if(permanentGroups.at(child).locked)return true;
    return false;
}
void repairGroupParents(){
    for(auto& entry:permanentGroups)if(!validGroupParent(entry.first,entry.second.parent))entry.second.parent.clear();
}
bool changeGroupParent(const juce::String& child,const juce::String& parent){
    if(pendingEdit||!validGroupParent(child,parent)||subtreeLocked(child)||groupLocked(parent))return false;
    auto& group=permanentGroups.at(child);if(group.parent==parent)return false;
    // Account for the depth of every descendant, not just the moved node.
    int above=0;auto cursor=parent;
    while(cursor.isNotEmpty()){++above;cursor=permanentGroups.at(cursor).parent;}
    for(const auto& id:groupDescendants({child})){
        int below=0;cursor=id;while(cursor!=child){++below;cursor=permanentGroups.at(cursor).parent;}
        if(above+below>=63)return false;
    }
    beginArrangementEdit();group.parent=parent;finishArrangementEdit();owner.repaint();repaint();return true;
}
std::set<juce::String> selectionKeys()const{
    std::set<juce::String> keys;
    for(const auto& k:selectedAudio)keys.insert(audioGroupKey(k.second));
    for(int id:selectedClipIds)keys.insert(midiGroupKey(id));
    return keys;
}
std::set<juce::String> selectedPermanentGroups()const{
    std::set<juce::String> result;
    for(const auto& key:selectionKeys()){auto id=groupFor(key);if(!groupingSuspended&&id.isNotEmpty())id=groupRoot(id);if(id.isNotEmpty())result.insert(id);}
    return result;
}
bool selectionLocked()const{
    for(const auto& key:selectedAudio)if(lockedMember(audioGroupKey(key.second)))return true;
    for(int id:selectedClipIds)if(lockedMember(midiGroupKey(id)))return true;
    return false;
}
std::set<juce::String> liveGroupKeys()const{
    std::set<juce::String> keys;
    for(const auto& clip:midiClips)keys.insert(midiGroupKey(clip.id));
    for(const auto& clip:instrumentClips)keys.insert(midiGroupKey(clip.id));
    for(int lane=0;lane<owner.getAudioTrackCount();++lane)
        for(const auto& clip:owner.audioEngine.getArrangementAudioClips(lane))keys.insert(audioGroupKey(clip.id));
    return keys;
}
void prunePermanentGroups(){
    if(permanentGroups.empty()){groupMacroMidiRoutes.clear();return;}
    const auto live=liveGroupKeys();
    for(auto it=permanentGroups.begin();it!=permanentGroups.end();){
        auto& members=it->second.members;
        for(auto m=members.begin();m!=members.end();)if(!live.count(*m))m=members.erase(m);else ++m;
        if(members.size()<2&&!it->second.container)it=permanentGroups.erase(it);else ++it;
    }
    repairGroupParents();rebuildGroupIndex();
}
void savePermanentGroups(juce::XmlElement& root)const{
    auto* xml=root.createNewChildElement("PermanentClipGroups");xml->setAttribute("version",1);
    for(const auto& entry:permanentGroups){
        auto* g=xml->createNewChildElement("Group");g->setAttribute("id",entry.first);
        g->setAttribute("name",entry.second.name);g->setAttribute("colour",entry.second.colour);g->setAttribute("locked",entry.second.locked);
        if(entry.second.parent.isNotEmpty())g->setAttribute("parent",entry.second.parent);
        if(entry.second.container)g->setAttribute("container",true);
        for(const auto& member:entry.second.members)g->createNewChildElement("Member")->setAttribute("key",member);
        if(std::any_of(entry.second.macros.begin(),entry.second.macros.end(),[](const auto& m){return !m.isDefault();})){
            auto* macros=g->createNewChildElement("Macros");
            for(size_t i=0;i<entry.second.macros.size();++i){
                const auto& m=entry.second.macros[i];if(m.isDefault())continue;
                auto* node=macros->createNewChildElement("Macro");
                node->setAttribute("slot",(int)i);node->setAttribute("name",m.name);node->setAttribute("colour",m.colour);
                node->setAttribute("value",m.value);if(m.stateA>=0.)node->setAttribute("stateA",m.stateA);if(m.stateB>=0.)node->setAttribute("stateB",m.stateB);node->setAttribute("gain",m.gain);node->setAttribute("pan",m.pan);
                node->setAttribute("invertGain",m.invertGain);node->setAttribute("invertPan",m.invertPan);
                node->setAttribute("gainMin",m.gainMin);node->setAttribute("gainMax",m.gainMax);
                node->setAttribute("panMin",m.panMin);node->setAttribute("panMax",m.panMax);
                if(m.midiCC>=0){node->setAttribute("midiChannel",m.midiChannel);node->setAttribute("midiCC",m.midiCC);}
                node->setAttribute("midiRelative",m.midiRelative);node->setAttribute("midiRelativeFormat",m.midiRelativeFormat);node->setAttribute("response",m.response);
            }
        }
    }
}
void loadPermanentGroups(const juce::XmlElement& root){
    permanentGroups.clear();memberGroups.clear();groupMacroMidiRoutes.clear();groupingSuspended=false;
    const auto* xml=root.getChildByName("PermanentClipGroups");
    if(!xml||xml->getIntAttribute("version")!=1)return;
    std::set<juce::String> used;int visited=0,total=0;
    for(auto* g=xml->getFirstChildElement();g&&visited++<4096;g=g->getNextElement()){
        if(!g->hasTagName("Group"))continue;
        const auto id=g->getStringAttribute("id").substring(0,128);
        if(id.isEmpty()||permanentGroups.count(id))continue;
        PermanentClipGroup group;group.name=g->getStringAttribute("name","Groupe").substring(0,80);
        group.colour=std::clamp(g->getIntAttribute("colour"),0,31);group.locked=g->getBoolAttribute("locked");
        group.parent=g->getStringAttribute("parent").substring(0,128);
        group.container=g->getBoolAttribute("container");
        for(auto* m=g->getFirstChildElement();m&&total++<32768;m=m->getNextElement()){
            const auto k=m->getStringAttribute("key");
            if(m->hasTagName("Member")&&k.length()<=256&&(k.startsWith("audio:")||k.startsWith("midi:"))&&!used.count(k))
                group.members.insert(k);
        }
        if(const auto* macros=g->getChildByName("Macros")){
            std::set<int> slots;std::set<std::pair<int,int>> midiKeys;int count=0;
            for(auto* node=macros->getFirstChildElement();node&&count++<8;node=node->getNextElement()){
                const int slot=node->getIntAttribute("slot",-1);
                if(!node->hasTagName("Macro")||slot<0||slot>=8||!slots.insert(slot).second)continue;
                GroupMacro m;m.name=node->getStringAttribute("name").substring(0,32);
                m.colour=node->getIntAttribute("colour",0);m.value=node->getDoubleAttribute("value",.5);
                m.stateA=node->getDoubleAttribute("stateA",-1.);m.stateB=node->getDoubleAttribute("stateB",-1.);
                m.gain=node->getBoolAttribute("gain");m.pan=node->getBoolAttribute("pan");
                m.invertGain=node->getBoolAttribute("invertGain");m.invertPan=node->getBoolAttribute("invertPan");
                m.gainMin=node->getDoubleAttribute("gainMin",-60.);m.gainMax=node->getDoubleAttribute("gainMax",12.);
                m.panMin=node->getDoubleAttribute("panMin",-100.);m.panMax=node->getDoubleAttribute("panMax",100.);
                m.midiChannel=node->getIntAttribute("midiChannel",0);m.midiCC=node->getIntAttribute("midiCC",-1);
                m.midiRelative=node->getBoolAttribute("midiRelative");m.midiRelativeFormat=node->getIntAttribute("midiRelativeFormat",0);m.response=node->getIntAttribute("response",0);
                if(m.valid()){
                    if(m.midiCC>=0&&!midiKeys.insert({m.midiChannel,m.midiCC}).second){m.midiChannel=0;m.midiCC=-1;}
                    group.macros[(size_t)slot]=m;
                }
            }
        }
        if(group.container)group.members.clear();
        if(group.container||group.members.size()>=2){used.insert(group.members.begin(),group.members.end());permanentGroups.emplace(id,std::move(group));}
    }
    repairGroupParents();rebuildGroupIndex();
}
std::vector<juce::String> matchingPermanentGroups(const juce::String& filter,int colour)const{
    std::vector<juce::String> ids;
    for(const auto& entry:permanentGroups)
        if((colour<0||entry.second.colour==colour)&&(filter.trim().isEmpty()||entry.second.name.containsIgnoreCase(filter.trim())))ids.push_back(entry.first);
    std::sort(ids.begin(),ids.end(),[&](const auto& a,const auto& b){
        const int order=permanentGroups.at(a).name.compareIgnoreCase(permanentGroups.at(b).name);
        return order==0?a<b:order<0;
    });
    return ids;
}
// Presentation only: no mutation of membership, selection or playback.
struct GroupTreeRow{juce::String id;int depth=0;bool hasChildren=false;};
std::vector<GroupTreeRow> visiblePermanentGroupTree(const std::set<juce::String>& collapsed)const{
    const auto sorted=matchingPermanentGroups("",-1);
    std::map<juce::String,std::vector<juce::String>> children;
    for(const auto& id:sorted){
        const auto& parent=permanentGroups.at(id).parent;
        children[permanentGroups.count(parent)?parent:juce::String{}].push_back(id);
    }
    std::vector<GroupTreeRow> result;result.reserve(sorted.size());
    std::vector<std::pair<juce::String,int>> stack;
    const auto& roots=children[juce::String{}];
    for(auto it=roots.rbegin();it!=roots.rend();++it)stack.emplace_back(*it,0);
    std::set<juce::String> visited;
    while(!stack.empty()){
        const auto node=stack.back();stack.pop_back();
        if(!visited.insert(node.first).second)continue;
        const auto it=children.find(node.first);
        const bool has=it!=children.end()&&!it->second.empty();
        result.push_back({node.first,node.second,has});
        if(has&&!collapsed.count(node.first))
            for(auto child=it->second.rbegin();child!=it->second.rend();++child)
                stack.emplace_back(*child,node.second+1);
    }
    return result;
}
struct GroupMemberView{juce::String key,label;int row=0;double start=0.;};
std::vector<GroupMemberView> permanentMemberViews(const std::set<juce::String>& ids)const{
    const auto members=hierarchicalMembers(ids);
    std::vector<GroupMemberView> views;
    auto addMidi=[&](const auto& clips,int rowOffset){
        for(const auto& clip:clips){const auto key=midiGroupKey(clip.id);
            if(members.count(key))views.push_back({key,clipNames.display(key,getLibertyTrackName(rowOffset+clip.trackLane)),rowOffset+clip.trackLane,clip.startSeconds});}
    };
    for(int lane=0;lane<owner.getAudioTrackCount();++lane)
        for(const auto& clip:owner.audioEngine.getArrangementAudioClips(lane)){
            const auto key=audioGroupKey(clip.id);if(members.count(key))views.push_back({key,clipNames.display(key,getLibertyTrackName(lane)),lane,clip.startSeconds});
        }
    addMidi(midiClips,owner.getAudioTrackCount());
    addMidi(instrumentClips,owner.getAudioTrackCount()+owner.getMidiTrackCount());
    std::sort(views.begin(),views.end(),[](const auto& a,const auto& b){if(a.start!=b.start)return a.start<b.start;if(a.row!=b.row)return a.row<b.row;return a.key<b.key;});
    return views;
}
bool selectPermanentIds(const std::set<juce::String>& ids,bool navigate=false){
    const auto views=permanentMemberViews(ids);if(views.empty())return false;
    selectedAudio.clear();selectedClipIds.clear();
    for(const auto& view:views){
        if(view.key.startsWith("audio:"))selectedAudio.insert({view.row,view.key.substring(6)});
        else selectedClipIds.insert(view.key.substring(5).getIntValue());
    }
    if(navigate){
        const auto& first=views.front();owner.selectedTrack=first.row;owner.setTrackScrollRows(first.row);
        if(!owner.audioEngine.isPlaying()){owner.playheadSeconds=first.start;owner.audioEngine.setCurrentTimeSeconds(first.start);}
    }
    owner.repaint();repaint();return true;
}
void expandPermanentSelection(){
    if(groupingSuspended||permanentGroups.empty())return;
    const auto ids=selectedPermanentGroups();if(ids.empty())return;
    const auto members=hierarchicalMembers(ids);
    for(const auto& clip:midiClips)if(members.count(midiGroupKey(clip.id)))selectedClipIds.insert(clip.id);
    for(const auto& clip:instrumentClips)if(members.count(midiGroupKey(clip.id)))selectedClipIds.insert(clip.id);
    for(int lane=0;lane<owner.getAudioTrackCount();++lane)
        for(const auto& clip:owner.audioEngine.getArrangementAudioClips(lane))
            if(members.count(audioGroupKey(clip.id)))selectedAudio.insert({lane,clip.id});
}
juce::String permanentKeyAt(juce::Point<int> p)const{
    const int lane=audioLaneAt(p);
    if(lane>=0){const auto id=audioAt(p);return id.isEmpty()?juce::String{}:audioGroupKey(id);}
    bool instrument=false;const int index=findClipAt(p,instrument);
    return index<0?juce::String{}:midiGroupKey((instrument?instrumentClips:midiClips)[(size_t)index].id);
}
bool selectPermanentAt(juce::Point<int> p,bool preserve,bool allowSuspended=false){
    const auto key=permanentKeyAt(p);
    if(key.isEmpty()||groupFor(key).isEmpty()||(groupingSuspended&&!allowSuspended))return false;
    if(!preserve||!selectionKeys().count(key)){selectedAudio.clear();selectedClipIds.clear();}
    const int lane=audioLaneAt(p);
    if(lane>=0)selectedAudio.insert({lane,audioAt(p)});
    else {bool instrument=false;const int index=findClipAt(p,instrument);if(index>=0)selectedClipIds.insert((instrument?instrumentClips:midiClips)[(size_t)index].id);}
    expandPermanentSelection();repaint();return true;
}
juce::String createPermanentContainer(){
    if(pendingEdit||permanentGroups.size()>=4096)return {};
    beginArrangementEdit();
    PermanentClipGroup g;g.name="Conteneur "+juce::String((int)permanentGroups.size()+1);g.container=true;
    const auto id=juce::Uuid().toString();
    permanentGroups.emplace(id,std::move(g));finishArrangementEdit();owner.repaint();repaint();return id;
}
// Portable structure presets deliberately omit clip IDs, audio, locks and
// parameters that are not yet implemented. Import creates empty containers.
std::unique_ptr<juce::XmlElement> exportGroupStructure(const juce::String& root)const{
    if(!permanentGroups.count(root))return {};
    auto xml=std::make_unique<juce::XmlElement>("LibertyGroupStructure");
    xml->setAttribute("version",1);
    std::map<juce::String,std::vector<juce::String>> children;
    for(const auto& id:matchingPermanentGroups("",-1)){
        const auto& g=permanentGroups.at(id);
        if(g.parent.isNotEmpty())children[g.parent].push_back(id);
    }
    struct ExportNode{juce::String first;int second;int depth;};
    std::vector<ExportNode> stack{{root,-1,0}};
    std::set<juce::String> seen;
    int index=0;
    while(!stack.empty()){
        const auto node=stack.back();stack.pop_back();
        if(!seen.insert(node.first).second||index>=4096||node.depth>=63)return {};
        const auto& g=permanentGroups.at(node.first);
        auto* row=xml->createNewChildElement("Node");
        const auto name=g.name.trim();
        if(name.isEmpty()||name.length()>80||g.colour<0||g.colour>31)return {};
        row->setAttribute("name",name);row->setAttribute("colour",g.colour);
        row->setAttribute("parent",node.second);
        const auto it=children.find(node.first);
        if(it!=children.end())for(auto child=it->second.rbegin();child!=it->second.rend();++child)
            stack.push_back({*child,index,node.depth+1});
        ++index;
    }
    return xml;
}
juce::String importGroupStructure(const juce::XmlElement& xml){
    if(pendingEdit||!xml.hasTagName("LibertyGroupStructure")||xml.getStringAttribute("version")!="1")return {};
    struct Node{juce::String name;int colour,parent,depth;};
    std::vector<Node> nodes;
    for(auto* row=xml.getFirstChildElement();row;row=row->getNextElement()){
        if(!row->hasTagName("Node")||row->getFirstChildElement()||nodes.size()>=4096||
           permanentGroups.size()+nodes.size()>=4096||!row->hasAttribute("parent")||!row->hasAttribute("colour"))return {};
        const auto name=row->getStringAttribute("name").trim();
        const int colour=row->getIntAttribute("colour",-1),parent=row->getIntAttribute("parent",-2);
        if(row->getStringAttribute("parent")!=juce::String(parent)||
           row->getStringAttribute("colour")!=juce::String(colour)||
           name.isEmpty()||name.length()>80||colour<0||colour>31||
           (nodes.empty()?parent!=-1:parent<0||parent>=(int)nodes.size()))return {};
        const int depth=parent<0?0:nodes[(size_t)parent].depth+1;
        if(depth>=63)return {};
        nodes.push_back({name,colour,parent,depth});
    }
    if(nodes.empty())return {};
    std::vector<juce::String> ids;ids.reserve(nodes.size());
    std::set<juce::String> allocated;
    for(size_t i=0;i<nodes.size();++i){
        auto id=juce::Uuid().toString();
        if(permanentGroups.count(id)||!allocated.insert(id).second)return {};
        ids.push_back(id);
    }
    beginArrangementEdit();
    for(size_t i=0;i<nodes.size();++i){
        const auto& node=nodes[i];PermanentClipGroup g;
        g.name=node.name;g.colour=node.colour;g.container=true;
        if(node.parent>=0)g.parent=ids[(size_t)node.parent];
        permanentGroups.emplace(ids[i],std::move(g));
    }
    rebuildGroupIndex();finishArrangementEdit();owner.repaint();repaint();return ids.front();
}
static std::unique_ptr<juce::XmlElement> factoryGroupStructure(int model){
    auto xml=std::make_unique<juce::XmlElement>("LibertyGroupStructure");xml->setAttribute("version",1);
    auto add=[&](const juce::String& name,int colour,int parent){
        auto* node=xml->createNewChildElement("Node");node->setAttribute("name",name);
        node->setAttribute("colour",colour);node->setAttribute("parent",parent);
    };
    if(model==1){
        add("Mixage",0,-1);add("Batterie",3,0);add("Basse",2,0);add("Instruments",1,0);add("Voix",6,0);add("Effets",5,0);
    }else if(model==2){
        add("Composition",1,-1);add("Rythme",3,0);add("Harmonie",2,0);add(juce::String::fromUTF8("Mélodie"),6,0);
        add("Couplet",9,0);add("Refrain",12,0);add("Pont",15,0);
    }else if(model==3){
        add("Mastering",6,-1);add(juce::String::fromUTF8("Références"),0,0);add("Mix original",1,0);
        add(juce::String::fromUTF8("Versions traitées"),2,0);add("Exports",3,0);
    }else return {};
    return xml;
}
bool editPermanentGroup(int action,juce::String name={},int colour=0,juce::String explicitId={}){
    if(pendingEdit)return false;
    const auto keys=selectionKeys();const auto ids=selectedPermanentGroups();
    if(action==54){
        if(keys.size()<2||!ids.empty()||permanentGroups.size()>=4096)return false;
        beginArrangementEdit();PermanentClipGroup g;
        g.name=name.isEmpty()?juce::String("Groupe ")+juce::String((int)permanentGroups.size()+1):name.substring(0,80);
        g.colour=std::clamp(colour,0,31);g.members=keys;permanentGroups.emplace(juce::Uuid().toString(),std::move(g));
    }else{
        if(explicitId.isEmpty()&&ids.size()!=1)return false;
        const auto id=explicitId.isEmpty()?*ids.begin():explicitId;
        if(!permanentGroups.count(id))return false;
        auto& g=permanentGroups.at(id);
        if(groupLocked(g.parent)||(action!=56&&subtreeLocked(id))||(g.container&&(action==59||action==60)))return false;
        beginArrangementEdit();
        if(action==55){if(name.trim().isEmpty()){pendingEdit.reset();return false;}g.name=name.trim().substring(0,80);g.colour=std::clamp(colour,0,31);}
        else if(action==56)g.locked=!g.locked;
        else if(action==57){const auto parent=g.parent;for(auto& entry:permanentGroups)if(entry.second.parent==id)entry.second.parent=parent;permanentGroups.erase(id);}
        else if(action==59){for(const auto& k:keys){const auto ownerId=groupFor(k);if(ownerId.isEmpty()||ownerId==id)g.members.insert(k);}}
        else if(action==60){for(const auto& k:keys)g.members.erase(k);if(g.members.size()<2)permanentGroups.erase(id);}
        else {pendingEdit.reset();return false;}
    }
    rebuildGroupIndex();finishArrangementEdit();owner.repaint();repaint();return true;
}
void showPermanentProperties(bool create){
    const auto keys=selectionKeys();const auto ids=selectedPermanentGroups();
    if(create?(keys.size()<2||!ids.empty()):ids.size()!=1)return;
    const auto old=create?PermanentClipGroup{}:permanentGroups.at(*ids.begin());
    if(old.locked)return;
    auto* dialog=new juce::AlertWindow(juce::String::fromUTF8(create?"Créer un groupe":"Propriétés du groupe"),juce::String::fromUTF8("Nom et couleur du groupe permanent"),juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("name",create?"Groupe "+juce::String((int)permanentGroups.size()+1):old.name,"Nom");
    dialog->addComboBox("colour",permanentColourNames(),"Couleur");
    dialog->getComboBoxComponent("colour")->setSelectedId(old.colour+1,juce::dontSendNotification);
    dialog->addButton("Appliquer",1,juce::KeyPress(juce::KeyPress::returnKey));dialog->addButton("Annuler",0,juce::KeyPress(juce::KeyPress::escapeKey));
    const auto signature=captureArrangement().signature;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,keys,signature,create](int result){
        std::unique_ptr<juce::AlertWindow> owned(dialog);
        if(result!=1||!safe||safe->selectionKeys()!=keys||safe->captureArrangement().signature!=signature)return;
        safe->editPermanentGroup(create?54:55,owned->getTextEditorContents("name"),owned->getComboBoxComponent("colour")->getSelectedId()-1);
    }),false);
}
void paintPermanentGroup(juce::Graphics& g,const juce::String& key,juce::Rectangle<float> bounds)const{
    const auto it=permanentGroups.find(groupFor(key));if(it==permanentGroups.end()||bounds.getWidth()<8.f||bounds.getHeight()<8.f)return;
    g.setColour(permanentGroupColour(it->second.colour));
    g.fillRect(bounds.withTrimmedTop(bounds.getHeight()-3.f).reduced(3.f,0.f));
    if(groupLocked(it->first)){g.setColour(juce::Colour(0xfff4cf72));g.drawRoundedRectangle(bounds.reduced(2.f),4.f,1.5f);}
}
struct ArrangementState {
    std::vector<Clip> midi,instruments;
    std::vector<std::vector<AudioClip>> audio;
    int selected=-1; bool instrument=false;
    juce::String signature;
    std::map<juce::String,juce::String> manualNames;
    std::map<juce::String,PermanentClipGroup> groups;
};
struct ArrangementEdit { ArrangementState before,after; };
std::vector<ArrangementEdit> undoEdits,redoEdits;
std::unique_ptr<ArrangementState> pendingEdit;
std::shared_ptr<std::atomic<bool>> asyncStretchCancel,smartAnalysisCancel;
std::set<AudioKey> selectedAudio;
std::map<AudioKey,double> audioOrigins;
AudioClip audioClipboard,audioDragOriginal;
bool audioClipboardValid=false;
int audioDragTrack=-1,audioDragMode=0;
juce::String audioDuplicateId;
double audioDragX=0,audioDragLength=0;
std::vector<MidiEngine::NoteEvent> stretchOriginalNotes;

ArrangementState captureArrangement() {
    syncActiveClip();
    ArrangementState state;state.midi=midiClips;state.instruments=instrumentClips;
    state.selected=activeIndex;state.instrument=activeInstrument;state.groups=permanentGroups;
    juce::XmlElement xml("Arrangement");saveProjectClips(xml);
    xml.deleteAllChildElementsWithTagName("ClipNames");
    state.signature=xml.toString()+namingSignature();
    for(const auto& e:clipNames.entries)state.manualNames[e.first]=e.second.manual;
    for(int t=0;t<owner.getAudioTrackCount();++t){
        auto clips=owner.audioEngine.getArrangementAudioClips(t);
        state.signature << "|track=" << t;
        for(const auto& c:clips){juce::XmlElement e("Audio");AudioEngine::writeAudioClipProperties(e,c);
            state.signature << e.toString() << ":" << juce::String::toHexString((juce::int64)(intptr_t)c.sourceBuffer.get());}
        state.audio.push_back(std::move(clips));
    }
    return state;
}
void beginArrangementEdit(bool preserveAudition=false){if(!pendingEdit){owner.audioEngine.setGroupMacroPreview({});if(!preserveAudition)clearGroupAudition();pendingEdit=std::make_unique<ArrangementState>(captureArrangement());}}
void finishArrangementEdit(){
    if(!pendingEdit)return;
    prunePermanentGroups();auto after=captureArrangement();
    if(pendingEdit->signature!=after.signature){
        undoEdits.push_back({std::move(*pendingEdit),std::move(after)});
        if(undoEdits.size()>16)undoEdits.erase(undoEdits.begin());
        redoEdits.clear();
        auto retainedBytes=[&](){std::set<const void*> seen;std::uint64_t bytes=0;
            for(const auto& edit:undoEdits)for(const auto* state:{&edit.before,&edit.after})for(const auto& lane:state->audio)for(const auto& clip:lane)
                if(clip.sourceBuffer&&seen.insert(clip.sourceBuffer.get()).second)bytes+=(std::uint64_t)clip.sourceBuffer->getNumSamples()*clip.sourceBuffer->getNumChannels()*sizeof(float);
            return bytes;};
        while(undoEdits.size()>1&&retainedBytes()>512ull*1024*1024)undoEdits.erase(undoEdits.begin());
    }
    pendingEdit.reset();
}
void clearArrangementHistory(){owner.audioEngine.setGroupMacroPreview({});clearGroupAudition();if(groupManager)groupManager->close();closeSilencePreview();if(smartAnalysisCancel)smartAnalysisCancel->store(true);if(asyncStretchCancel)asyncStretchCancel->store(true);undoEdits.clear();redoEdits.clear();pendingEdit.reset();selectedAudio.clear();audioOrigins.clear();audioClipboardValid=false;audioDragTrack=-1;audioDuplicateId.clear();}
bool restoreArrangement(const ArrangementState& state){
    if(state.audio.size()!=(size_t)owner.getAudioTrackCount())return false;
    owner.audioEngine.setGroupMacroPreview({});clearGroupAudition();const auto previous=captureArrangement();
    for(int t=0;t<owner.getAudioTrackCount();++t){
        if(!owner.audioEngine.replaceArrangementAudioClips(t,state.audio[(size_t)t])){
            for(int back=0;back<t;++back)owner.audioEngine.replaceArrangementAudioClips(back,previous.audio[(size_t)back]);
            return false;
        }
        refreshAudio(t);
    }
    for(auto& e:clipNames.entries){const auto it=state.manualNames.find(e.first);e.second.manual=it==state.manualNames.end()?juce::String{}:it->second;}
    inlineMidiFinishGesture();inlineMidiClearSelection();
    activeIndex=-1;midiClips=state.midi;instrumentClips=state.instruments;permanentGroups=state.groups;rebuildGroupIndex();
    owner.midiEngine.clear();
    if(state.selected>=0)selectClip(state.instrument,state.selected);
    selectedClipIds.clear();selectedAudio.clear();syncPlayback();owner.repaint();repaint();return true;
}
bool undoArrangement(bool redo){
    finishArrangementEdit();auto& from=redo?redoEdits:undoEdits;auto& to=redo?undoEdits:redoEdits;
    if(from.empty()){operationMessage=juce::String::fromUTF8("Aucune opération d’arrangement à restaurer");repaint();return true;}
    // A dock edit or a changed track structure must never be silently overwritten.
    const auto current=captureArrangement();const auto& expected=redo?from.back().before:from.back().after;
    if(current.signature!=expected.signature){clearArrangementHistory();operationMessage=juce::String::fromUTF8("Historique réinitialisé après une modification externe");repaint();return true;}
    if(!restoreArrangement(redo?from.back().after:from.back().before)){operationMessage=juce::String::fromUTF8("Restauration impossible");repaint();return true;}
    to.push_back(std::move(from.back()));from.pop_back();operationMessage=juce::String::fromUTF8(redo?"Opération rétablie":"Opération annulée");repaint();return true;
}
int audioLaneAt(juce::Point<int> p)const {
    if(p.x<owner.trackHeaderWidth||p.y<owner.getArrangeTop()||p.y>=owner.getMixerTop())return -1;
    const int t=owner.getArrangeTrackAtY(p.y);return t>=0&&t<owner.getAudioTrackCount()?t:-1;
}
juce::Rectangle<int> audioBounds(int track,const AudioClip& c)const {
    Clip proxy;proxy.startSeconds=c.startSeconds;proxy.lengthSeconds=c.lengthSeconds;int x=0,w=0;
    if(!clipPixelBounds(proxy,x,w))return {};
    return {x,owner.getArrangeTrackTop(track)+4,w,owner.getArrangeTrackHeight(track)-8};
}
juce::String audioAt(juce::Point<int> p)const {
    const int t=audioLaneAt(p);if(t<0)return {};
    const auto clips=owner.audioEngine.getArrangementAudioClips(t);
    for(auto it=clips.rbegin();it!=clips.rend();++it)if(audioBounds(t,*it).contains(p))return it->id;
    return {};
}
// The fade grip follows the current endpoint, not the clip corner.
int audioFadeHandleAt(juce::Point<int> p) const {
    if(activeArrangeTool!=0)return 0;
    const int t=audioLaneAt(p);if(t<0)return 0;
    const auto id=audioAt(p);if(id.isEmpty())return 0;
    for(const auto& c:owner.audioEngine.getArrangementAudioClips(t)){
        if(c.id!=id || !c.sourceBuffer || c.lengthSeconds<=0.0)continue;
        const auto box=audioBounds(t,c);
        if(box.getWidth()<=36 || box.getHeight()<=32)return 0;
        const float fi=juce::jlimit(0.0f,(float)box.getWidth(),(float)(box.getWidth()*c.fadeInSeconds/c.lengthSeconds));
        const float fo=juce::jlimit(0.0f,(float)box.getWidth(),(float)(box.getWidth()*c.fadeOutSeconds/c.lengthSeconds));
        const float inX=(float)box.getX()+fi;
        const float outX=(float)box.getRight()-fo;
        const bool close=std::abs(inX-outX)<18.0f;
        // Match the staggered grip drawing so each handle stays selectable.
        const float inY=(float)box.getY()+24.0f-(close?5.0f:0.0f);
        const float outY=(float)box.getY()+24.0f+(close?5.0f:0.0f);
        const float inDx=std::abs((float)p.x-inX);
        const float outDx=std::abs((float)p.x-outX);
        const float inDy=std::abs((float)p.y-inY);
        const float outDy=std::abs((float)p.y-outY);
        const float inDistance=inDx*inDx+inDy*inDy;
        const float outDistance=outDx*outDx+outDy*outDy;
        const bool inHit=inDx<=12.0f && inDy<=12.0f;
        const bool outHit=outDx<=12.0f && outDy<=12.0f;
        // In a tight overlap, prefer the visibly upper/lower handle.
        // This also avoids equal-distance ambiguity at the shared midpoint.
        if(close && inHit && outHit){
            const float midY=(inY+outY)*0.5f;
            if((float)p.y<midY)return 8;
            if((float)p.y>midY)return 9;
        }
        if(inHit && (!outHit || inDistance<=outDistance))return 8;
        if(outHit)return 9;
        return 0;
    }
    return 0;
}
struct CrossfadeGrip { int track=-1; juce::String id; int mode=0; };
CrossfadeGrip crossfadeGripAt(juce::Point<int> p)const {
    if(activeArrangeTool!=0)return {};
    const int track=audioLaneAt(p);
    const double pixels=getLibertyTimelinePixelsPerSecond();
    if(track<0 || !std::isfinite(pixels) || pixels<=0)return {};
    const auto clips=owner.audioEngine.getArrangementAudioClips(track);
    for(auto it=clips.rbegin();it!=clips.rend();++it){
        const auto& c=*it;
        if(!c.sourceBuffer || c.autoCrossfadeInEnd<=c.autoCrossfadeInStart)continue;
        const auto bounds=audioBounds(track,c);
        if(bounds.getHeight()<43 || bounds.getWidth()<=36)continue;
        const int y=bounds.getBottom()-11;
        if(std::abs(p.y-y)>9)continue;
        const double left=owner.trackHeaderWidth+c.autoCrossfadeInStart*pixels;
        const double right=owner.trackHeaderWidth+c.autoCrossfadeInEnd*pixels;
        if(right-left<15.0){
            if(std::abs(p.x-0.5*(left+right))<=9)return {track,c.id,11};
            continue;
        }
        const double dl=std::abs(p.x-left),dr=std::abs(p.x-right);
        if(dl<=9.0 && dl<=dr)return {track,c.id,10};
        if(dr<=9.0)return {track,c.id,11};
    }
    return {};
}
AudioKey crossfadeAt(juce::Point<int> p)const {
    const int track=audioLaneAt(p);
    const double px=getLibertyTimelinePixelsPerSecond();
    if(track<0 || !std::isfinite(px) || px<=0.0)return {-1,{}};
    const double time=((double)p.x-owner.trackHeaderWidth)/px;
    for(const auto& c:owner.audioEngine.getArrangementAudioClips(track)){
        if(c.autoCrossfadeOverlapEnd>c.autoCrossfadeOverlapStart && c.autoCrossfadeOverlapStart>=0.0
           && time>=c.autoCrossfadeOverlapStart && time<c.autoCrossfadeOverlapEnd
           && audioBounds(track,c).contains(p))return {track,c.id};
    }
    return {-1,{}};
}
// Non-destructive audio clip editor. The original source buffer is never
// copied, rewritten or modified by this panel. A single APPLY creates one
// Arrangement Undo transaction, and CANCEL has no side effects.
class AudioClipEditPanel final : public juce::Component {
public:
    AudioClipEditPanel(const AudioClip& initial,
                       std::function<bool(const AudioClip&)> onApply)
       : original(initial),apply(std::move(onApply))
    {
        setSize(560,495);
        auto slider=[this](juce::Slider& control,double low,double high,
                           double value,double interval,const juce::String& suffix){
            control.setSliderStyle(juce::Slider::LinearHorizontal);
            control.setRange(low,high,interval);
            control.setValue(juce::jlimit(low,high,value),juce::dontSendNotification);
            control.setTextBoxStyle(juce::Slider::TextBoxRight,false,110,28);
            control.setTextValueSuffix(suffix);
            control.setColour(juce::Slider::backgroundColourId,juce::Colour(0xff182f42));
            control.setColour(juce::Slider::trackColourId,juce::Colour(0xff69abc9));
            control.setColour(juce::Slider::thumbColourId,juce::Colour(0xffffd48f));
            control.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xfff0f7ff));
            control.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colour(0xff142638));
            control.setColour(juce::Slider::textBoxOutlineColourId,juce::Colour(0xff507b98));
            addAndMakeVisible(control);
        };
        slider(gain,0,400,initial.clipGain*100.0,0.01," %");
        slider(pan,-100,100,initial.clipPan*100.0,0.1," %");
        slider(pitch,-48,48,initial.pitchSemitones,0.01,
               juce::String::fromUTF8(" demi-tons"));
        slider(fadeIn,0,initial.lengthSeconds,initial.fadeInSeconds,0.001," s");
        slider(fadeOut,0,initial.lengthSeconds,initial.fadeOutSeconds,0.001," s");
        reverse.setButtonText(juce::String::fromUTF8("LECTURE INVERSÉE"));
        muted.setButtonText(juce::String::fromUTF8("CLIP MUET"));
        reverse.setToggleState(initial.reverse,juce::dontSendNotification);
        muted.setToggleState(initial.muted,juce::dontSendNotification);
        for(auto* toggle:{&reverse,&muted}){
            toggle->setColour(juce::ToggleButton::textColourId,
                              juce::Colour(0xffeef7fc));
            toggle->setColour(juce::ToggleButton::tickColourId,
                              juce::Colour(0xffffd48f));
            addAndMakeVisible(*toggle);
        }
        confirm.setButtonText(juce::String::fromUTF8("APPLIQUER"));
        cancel.setButtonText(juce::String::fromUTF8("ANNULER"));
        confirm.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff286482));
        cancel.setColour(juce::TextButton::buttonColourId,juce::Colour(0xff23394c));
        for(auto* button:{&confirm,&cancel}){
            button->setColour(juce::TextButton::textColourOffId,
                              juce::Colour(0xfff4f8fc));
            addAndMakeVisible(*button);
        }
        confirm.onClick=[this]{
            const auto current=values();
            if(apply&&apply(current))closeDialog();
        };
        cancel.onClick=[this]{closeDialog();};
    }

    AudioClip values() const {
        auto result=original;
        result.clipGain=(float)(gain.getValue()/100.0);
        result.clipPan=(float)(pan.getValue()/100.0);
        result.pitchSemitones=pitch.getValue();
        result.fadeInSeconds=fadeIn.getValue();
        result.fadeOutSeconds=fadeOut.getValue();
        result.reverse=reverse.getToggleState();
        result.muted=muted.getToggleState();
        return result;
    }
    void setValuesForTest(double gainPercent,double semitones,double in,double out,
                          bool backwards,bool silent){
        gain.setValue(gainPercent,juce::sendNotificationSync);
        pitch.setValue(semitones,juce::sendNotificationSync);
        fadeIn.setValue(in,juce::sendNotificationSync);
        fadeOut.setValue(out,juce::sendNotificationSync);
        reverse.setToggleState(backwards,juce::sendNotificationSync);
        muted.setToggleState(silent,juce::sendNotificationSync);
    }
    void setPanForTest(double percent){pan.setValue(percent,juce::sendNotificationSync);}
    bool clickApplyForTest(){
        if(!confirm.onClick)return false;
        confirm.onClick();return true;
    }
    bool clickCancelForTest(){
        if(!cancel.onClick)return false;
        cancel.onClick();return true;
    }
    bool controlsWithinBoundsForTest()const{
        const juce::Component* controls[]={
            &gain,&pan,&pitch,&fadeIn,&fadeOut,&reverse,&muted,&confirm,&cancel};
        for(const auto* item:controls)
            if(!getLocalBounds().contains(item->getBounds()))return false;
        return true;
    }
    void resized()override{
        const int x=22,w=getWidth()-44;
        gain.setBounds(x+160,92,w-160,38);
        pan.setBounds(x+160,145,w-160,38);
        pitch.setBounds(x+160,198,w-160,38);
        fadeIn.setBounds(x+160,251,w-160,38);
        fadeOut.setBounds(x+160,304,w-160,38);
        reverse.setBounds(x,368,w/2-10,30);
        muted.setBounds(x+w/2,368,w/2-10,30);
        cancel.setBounds(getWidth()-276,432,115,40);
        confirm.setBounds(getWidth()-148,432,126,40);
    }
    void paint(juce::Graphics& g)override{
        g.setGradientFill(juce::ColourGradient(
            juce::Colour(0xff203c50),0.f,0.f,
            juce::Colour(0xff101d2e),0.f,(float)getHeight(),false));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(1.f),11.f);
        g.setColour(juce::Colour(0xff597f99));
        g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(1.f),11.f,1.5f);
        g.setColour(juce::Colour(0xffffd48f));
        g.fillRoundedRectangle(juce::Rectangle<float>(22,22,4,37),2.f);
        g.setColour(juce::Colour(0xfff3f9ff));
        g.setFont(juce::Font(24.f,juce::Font::bold));
        g.drawText(juce::String::fromUTF8("ÉDITION DU CLIP AUDIO"),
                   37,23,getWidth()-56,36,juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff9db8c9));
        g.setFont(juce::Font(12.f));
        g.drawFittedText(original.sourceName,23,64,getWidth()-46,19,
                         juce::Justification::centredLeft,1);
        g.setColour(juce::Colour(0xffffd48f));
        g.setFont(juce::Font(13.f,juce::Font::bold));
        const juce::String labels[]={
            juce::String::fromUTF8("GAIN DU CLIP"),
            "PANORAMIQUE",
            juce::String::fromUTF8("TRANSPOSITION"),
            juce::String::fromUTF8("FONDU D’ENTRÉE"),
            juce::String::fromUTF8("FONDU DE SORTIE")};
        for(int i=0;i<5;++i)
            g.drawText(labels[i],23,99+53*i,160,25,
                       juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff8baabb));
        g.setFont(juce::Font(11.f));
        g.drawText(juce::String::fromUTF8("Édition non destructive — Undo/Redo"),
                   23,446,248,24,juce::Justification::centredLeft);
    }
private:
    void closeDialog(){
        if(auto* w=findParentComponentOfClass<juce::DialogWindow>())
            w->exitModalState(0);
    }
    AudioClip original;
    std::function<bool(const AudioClip&)> apply;
    juce::Slider gain,pan,pitch,fadeIn,fadeOut;
    juce::ToggleButton reverse,muted;
    juce::TextButton confirm,cancel;
};

// All editor settings reach the existing audio engine. Never change media,
// warp markers, clip placement, source offset, or crossfade preferences here.
bool applyAudioClipEdit(int track,const juce::String& id,const AudioClip& proposed,const AudioClip* opened=nullptr){
    if(track<0||track>=owner.getAudioTrackCount()||lockedMember(audioGroupKey(id)))return false;
    auto clips=owner.audioEngine.getArrangementAudioClips(track);
    auto it=std::find_if(clips.begin(),clips.end(),
                         [&](const AudioClip& c){return c.id==id;});
    if(it==clips.end())return false;
    AudioClip merged=proposed;
    if(opened){
        // A dialog can remain open while another edit changes the timeline.
        // Never overwrite changed media, geometry or conflicting parameters.
        if(it->sourceBuffer!=opened->sourceBuffer||it->sourcePath!=opened->sourcePath||
           it->sourceSampleRate!=opened->sourceSampleRate||
           it->startSeconds!=opened->startSeconds||it->lengthSeconds!=opened->lengthSeconds||
           it->offsetSeconds!=opened->offsetSeconds||it->trimStartFraction!=opened->trimStartFraction||
           it->trimEndFraction!=opened->trimEndFraction)return false;
        const auto merge=[](auto original,auto current,auto requested,auto& result){
            if(requested==original){result=current;return true;}
            if(current!=original&&current!=requested)return false;
            result=requested;return true;
        };
        if(!merge(opened->clipGain,it->clipGain,proposed.clipGain,merged.clipGain)||
           !merge(opened->clipPan,it->clipPan,proposed.clipPan,merged.clipPan)||
           !merge(opened->pitchSemitones,it->pitchSemitones,proposed.pitchSemitones,merged.pitchSemitones)||
           !merge(opened->fadeInSeconds,it->fadeInSeconds,proposed.fadeInSeconds,merged.fadeInSeconds)||
           !merge(opened->fadeOutSeconds,it->fadeOutSeconds,proposed.fadeOutSeconds,merged.fadeOutSeconds)||
           !merge(opened->reverse,it->reverse,proposed.reverse,merged.reverse)||
           !merge(opened->muted,it->muted,proposed.muted,merged.muted))return false;
    }
    if(it->clipGain==merged.clipGain
       &&it->clipPan==merged.clipPan
       &&it->pitchSemitones==merged.pitchSemitones
       &&it->fadeInSeconds==merged.fadeInSeconds
       &&it->fadeOutSeconds==merged.fadeOutSeconds
       &&it->reverse==merged.reverse
       &&it->muted==merged.muted)return false;
    auto edited=*it;
    edited.clipGain=merged.clipGain;
    edited.clipPan=merged.clipPan;
    edited.pitchSemitones=merged.pitchSemitones;
    edited.fadeInSeconds=merged.fadeInSeconds;
    edited.fadeOutSeconds=merged.fadeOutSeconds;
    edited.reverse=merged.reverse;
    edited.muted=merged.muted;
    if(!AudioEngine::validAudioClip(edited)
       ||edited.fadeInSeconds>edited.lengthSeconds
       ||edited.fadeOutSeconds>edited.lengthSeconds)return false;
    beginArrangementEdit();
    *it=std::move(edited);
    const bool applied=owner.audioEngine.replaceArrangementAudioClips(track,clips);
    if(applied){
        operationMessage=juce::String::fromUTF8("Réglages du clip audio appliqués");
        selectedAudio.clear();selectedClipIds.clear();selectedAudio.insert({track,id});
        refreshAudio(track);
        owner.repaint();repaint();
    }
    finishArrangementEdit();
    return applied;
}
// The same curve editor serves single clips and explicit group subtrees.
class ClipAutomationPanel final:public juce::Component{
    using Curve=AudioEngine::ClipAutomationCurve;
    using Point=AudioEngine::ClipAutomationPoint;
    using Ptr=AudioEngine::ClipAutomationPtr;
    std::array<Curve,2> curves;
    std::array<bool,2> active{{false,false}},dirty{{false,false}};
    juce::ComboBox parameter,mode,shape;
    juce::Slider handle1,handle2;
    juce::ToggleButton snap{juce::String::fromUTF8("Grille musicale")};
    juce::TextButton copy{"Copier"},cut{"Couper"},paste{"Coller"},duplicate{"Dupliquer"};
    double gridStep=0.,gridOrigin=0.;
    juce::TextButton remove{"Supprimer le point"},clear{"Effacer la courbe"},apply{"Appliquer"},cancel{"Annuler"};
    std::function<bool(const std::array<Ptr,2>&,const std::array<bool,2>&)> onApply;
    int selected=-1;
    std::set<int> selection;
    std::vector<Point> dragOriginal,clipboard;
    int clipboardChannel=-1;
    bool marquee=false;
    int draggedHandle=0;
    juce::Point<float> anchor;
    juce::Rectangle<float> selectionRect;
    int channel()const{return parameter.getSelectedId()==2?1:0;}
    juce::Rectangle<float> plot()const{return {46.f,76.f,568.f,218.f};}
    float low()const{return channel()==1?-1.f:0.f;}
    float high()const{return channel()==1?1.f:4.f;}
    juce::Point<float> position(const Point& p)const{
        const auto r=plot();return {r.getX()+r.getWidth()*(float)p.time,r.getBottom()-r.getHeight()*(p.value-low())/(high()-low())};
    }
    bool bezierSelected()const{
        const auto& pts=curves[(size_t)channel()].points;
        return selected>=0&&selected+1<(int)pts.size()&&pts[(size_t)selected].shape==5;
    }
    juce::Point<float> bezierHandlePosition(int index)const{
        const auto& pts=curves[(size_t)channel()].points;
        const auto& a=pts[(size_t)selected];const auto& b=pts[(size_t)selected+1];
        const double fraction=index==1?1./3.:2./3.;
        return position({a.time+(b.time-a.time)*fraction,a.value+(b.value-a.value)*(float)(index==1?a.handle1:a.handle2),0});
    }
    bool editableBezierHandles()const{
        if(!bezierSelected())return false;
        const auto& pts=curves[(size_t)channel()].points;
        const auto& a=pts[(size_t)selected];const auto& b=pts[(size_t)selected+1];
        // Cropped cubic segments are converted to equivalent local control points.
        return a.domainStart==0.&&a.domainEnd==1.&&std::abs(b.value-a.value)>1.e-6f;
    }
    double quantize(double t)const{
        return snap.getToggleState()&&gridStep>0.?gridOrigin+std::round((t-gridOrigin)/gridStep)*gridStep:t;
    }
    bool hasInteriorSelection()const{
        const auto& pts=curves[(size_t)channel()].points;
        return std::any_of(selection.begin(),selection.end(),[&](int i){return i>0&&i+1<(int)pts.size();});
    }
    void deleteSelection(){
        auto& pts=curves[(size_t)channel()].points;
        for(auto it=selection.rbegin();it!=selection.rend();++it)
            if(*it>0&&*it+1<(int)pts.size())pts.erase(pts.begin()+*it);
        selected=-1;selection.clear();mark();
    }
    bool copySelection(){
        if(!hasInteriorSelection())return false;
        clipboard.clear();clipboardChannel=channel();
        const auto& pts=curves[(size_t)channel()].points;
        for(int i:selection)if(i>0&&i+1<(int)pts.size())clipboard.push_back(pts[(size_t)i]);
        refresh();return !clipboard.empty();
    }
    void pasteSelection(){
        if(clipboard.empty()||clipboardChannel!=channel())return;
        auto& pts=curves[(size_t)channel()].points;
        if(pts.size()+clipboard.size()>AudioEngine::maxClipAutomationPoints)return;
        const double step=gridStep>0.?gridStep:1./16.;
        const double target=selected>=0&&selected<(int)pts.size()?pts[(size_t)selected].time+step:clipboard.back().time+step;
        const double delta=quantize(target)-clipboard.front().time;
        auto next=pts;
        std::vector<double> inserted;
        for(auto point:clipboard){
            point.time+=delta;
            if(point.time<=0.||point.time>=1.)return;
            const auto it=std::lower_bound(next.begin(),next.end(),point.time,[](const Point& a,double t){return a.time<t;});
            if((it!=next.end()&&std::abs(it->time-point.time)<1.e-6)||(it!=next.begin()&&std::abs((it-1)->time-point.time)<1.e-6))return;
            inserted.push_back(point.time);next.insert(it,point);
        }
        pts=std::move(next);selection.clear();
        for(size_t i=0;i<pts.size();++i)if(std::find(inserted.begin(),inserted.end(),pts[i].time)!=inserted.end())selection.insert((int)i);
        selected=selection.empty()?-1:*selection.rbegin();mark();
    }
    void refresh(){
        const int ch=channel();auto& c=curves[(size_t)ch];
        mode.setSelectedId(c.relative?1:2,juce::dontSendNotification);
        const bool exists=selected>=0&&selected<(int)c.points.size();
        shape.setSelectedId(exists?c.points[(size_t)selected].shape+1:1,juce::dontSendNotification);
        shape.setEnabled(exists&&selected+1<(int)c.points.size());
        const bool bezier=bezierSelected();
        handle1.setEnabled(bezier);handle2.setEnabled(bezier);
        handle1.setValue(bezier?c.points[(size_t)selected].handle1:1./3.,juce::dontSendNotification);
        handle2.setValue(bezier?c.points[(size_t)selected].handle2:2./3.,juce::dontSendNotification);
        remove.setEnabled(hasInteriorSelection());copy.setEnabled(hasInteriorSelection());cut.setEnabled(hasInteriorSelection());
        duplicate.setEnabled(hasInteriorSelection());paste.setEnabled(!clipboard.empty()&&clipboardChannel==ch);
        clear.setEnabled(active[(size_t)ch]);repaint();
    }
    void mark(){const auto ch=(size_t)channel();active[ch]=dirty[ch]=true;refresh();}
    void close(){if(auto* d=findParentComponentOfClass<juce::DialogWindow>())d->exitModalState(0);}
public:
    ClipAutomationPanel(Ptr gain,Ptr pan,std::function<bool(const std::array<Ptr,2>&,const std::array<bool,2>&)> cb,double step=0.,double origin=0.):gridStep(step),gridOrigin(origin),onApply(std::move(cb)){
        const Ptr initial[]={gain,pan};
        for(size_t i=0;i<2;++i){
            if(initial[i]){curves[i]=*initial[i];for(auto& point:curves[i].points)AudioEngine::normalizeBezierSegment(point);active[i]=true;}
            else {const float neutral=i==0?1.f:0.f;curves[i].points={{0.,neutral,0},{1.,neutral,0}};}
        }
        parameter.addItem(juce::String::fromUTF8("Gain (linéaire)"),1);parameter.addItem("Panoramique",2);parameter.setSelectedId(1);
        mode.addItem("Relatif",1);mode.addItem("Absolu",2);
        shape.addItem(juce::String::fromUTF8("Linéaire"),1);shape.addItem("Quadratique",2);shape.addItem("Courbe en S",3);shape.addItem("Exponentielle",4);shape.addItem("Logarithmique",5);shape.addItem(juce::String::fromUTF8("Bézier cubique"),6);
        for(auto* c:std::initializer_list<juce::Component*>{&parameter,&mode,&shape,&snap,&remove,&clear,&apply,&cancel,&copy,&cut,&paste,&duplicate,&handle1,&handle2})addAndMakeVisible(c);
        for(auto* slider:{&handle1,&handle2}){slider->setSliderStyle(juce::Slider::LinearHorizontal);slider->setRange(0.,1.,.001);slider->setTextBoxStyle(juce::Slider::TextBoxRight,false,58,24);}
        handle1.onValueChange=[this]{auto& pts=curves[(size_t)channel()].points;if(selected<0||selected+1>=(int)pts.size()||pts[(size_t)selected].shape!=5)return;auto& p=pts[(size_t)selected];p.handle1=std::min(handle1.getValue(),p.handle2);p.domainStart=0.;p.domainEnd=1.;mark();};
        handle2.onValueChange=[this]{auto& pts=curves[(size_t)channel()].points;if(selected<0||selected+1>=(int)pts.size()||pts[(size_t)selected].shape!=5)return;auto& p=pts[(size_t)selected];p.handle2=std::max(handle2.getValue(),p.handle1);p.domainStart=0.;p.domainEnd=1.;mark();};
        snap.setEnabled(gridStep>0.);snap.setToggleState(gridStep>0.,juce::dontSendNotification);
        if(gridStep<=0.)snap.setButtonText("Grille indisponible");
        parameter.onChange=[this]{selected=-1;selection.clear();refresh();};
        mode.onChange=[this]{curves[(size_t)channel()].relative=mode.getSelectedId()==1;mark();};
        shape.onChange=[this]{auto& points=curves[(size_t)channel()].points;for(int i:selection)if(i>=0&&i+1<(int)points.size()){auto& p=points[(size_t)i];p.shape=shape.getSelectedId()-1;p.domainStart=0.;p.domainEnd=1.;}mark();};
        remove.onClick=[this]{if(hasInteriorSelection())deleteSelection();};
        copy.onClick=[this]{copySelection();};cut.onClick=[this]{if(copySelection())deleteSelection();};
        paste.onClick=[this]{pasteSelection();};duplicate.onClick=[this]{if(copySelection())pasteSelection();};
        clear.onClick=[this]{const auto ch=(size_t)channel();const float neutral=ch==0?1.f:0.f;curves[ch].points={{0.,neutral,0},{1.,neutral,0}};active[ch]=false;dirty[ch]=true;selected=-1;selection.clear();refresh();};
        cancel.onClick=[this]{close();};
        apply.onClick=[this]{
            std::array<Ptr,2> result;
            for(size_t i=0;i<2;++i)if(active[i]){
                if(!AudioEngine::validClipAutomation(curves[i],i==1))return;
                result[i]=std::make_shared<const Curve>(curves[i]);
            }
            if(!dirty[0]&&!dirty[1]){close();return;}
            if(onApply&&onApply(result,dirty))close();
            else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,"Automation",juce::String::fromUTF8("Le projet a changé ou les clips sont verrouillés."));
        };
        setSize(660,488);refresh();
    }
    void resized()override{
        parameter.setBounds(20,12,200,30);mode.setBounds(230,12,145,30);shape.setBounds(385,12,255,30);
        snap.setBounds(20,312,265,28);remove.setBounds(295,312,165,28);clear.setBounds(470,312,170,28);
        copy.setBounds(20,350,145,28);cut.setBounds(175,350,145,28);paste.setBounds(330,350,145,28);duplicate.setBounds(485,350,155,28);
        handle1.setBounds(110,390,205,28);handle2.setBounds(435,390,205,28);
        cancel.setBounds(380,438,120,32);apply.setBounds(510,438,130,32);
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));const auto r=plot();
        g.setColour(juce::Colour(0xff1b2e40));g.fillRect(r);
        g.setColour(juce::Colour(0xff3b5367));
        if(gridStep>0.){
            const double first=gridOrigin+std::ceil(-gridOrigin/gridStep)*gridStep;
            const double stride=gridStep*std::max(1.,std::ceil(1./(gridStep*160.)));
            for(double t=first;t<=1.;t+=stride){const float x=r.getX()+r.getWidth()*(float)t;g.drawVerticalLine((int)x,r.getY(),r.getBottom());}
        }else for(int i=0;i<=16;++i){const float x=r.getX()+r.getWidth()*i/16.f;g.drawVerticalLine((int)x,r.getY(),r.getBottom());}
        for(int i=0;i<=4;++i){const float y=r.getY()+r.getHeight()*i/4.f;g.drawHorizontalLine((int)y,r.getX(),r.getRight());}
        const auto& c=curves[(size_t)channel()];
        juce::Path line;
        for(int i=0;i<=568;++i){
            const double t=i/568.;const auto pos=position({t,AudioEngine::evaluateClipAutomation(c,t),0});
            if(i==0)line.startNewSubPath(pos);else line.lineTo(pos);
        }
        g.setColour(juce::Colour(active[(size_t)channel()]?0xff67cce4:0xff718396));g.strokePath(line,juce::PathStrokeType(2.f));
        for(size_t i=0;i<c.points.size();++i){
            const auto p=position(c.points[i]);g.setColour(juce::Colour(selection.count((int)i)?0xffffd48f:0xff9addeb));
            g.fillEllipse(p.x-4.f,p.y-4.f,8.f,8.f);
        }
        if(editableBezierHandles()){
            const auto h1=bezierHandlePosition(1),h2=bezierHandlePosition(2);
            const auto a=position(c.points[(size_t)selected]),b=position(c.points[(size_t)selected+1]);
            g.setColour(juce::Colour(0xffd3ae68));g.drawLine({a,h1},1.2f);g.drawLine({b,h2},1.2f);
            g.fillRect(h1.x-4.f,h1.y-4.f,8.f,8.f);g.fillRect(h2.x-4.f,h2.y-4.f,8.f,8.f);
        }
        g.setColour(juce::Colour(0xffd9eafa));g.setFont(12.f);
        g.drawText(juce::String::fromUTF8(editableBezierHandles()?"Bézier : glissez les poignées dorées verticalement.":"Clic : créer | Maj : sélection multiple / rectangle | Glisser : déplacer"),20,48,620,20,juce::Justification::centredLeft);
        if(marquee){g.setColour(juce::Colour(0x3367cce4));g.fillRect(selectionRect);g.setColour(juce::Colour(0xff67cce4));g.drawRect(selectionRect,1.f);}
        g.setColour(juce::Colour(0xffd9eafa));
        g.drawText(juce::String(high(),1),2,66,40,20,juce::Justification::centredRight);
        g.drawText(juce::String(low(),1),2,284,40,20,juce::Justification::centredRight);
        g.drawText("0 %",46,294,80,18,juce::Justification::centredLeft);
        g.drawText("100 %",534,294,80,18,juce::Justification::centredRight);
        g.drawText("Tension 1",20,390,88,28,juce::Justification::centredLeft);g.drawText("Tension 2",340,390,90,28,juce::Justification::centredLeft);
    }
    void mouseDown(const juce::MouseEvent& e)override{
        if(!plot().expanded(5.f).contains(e.position))return;
        auto& pts=curves[(size_t)channel()].points;anchor=e.position;dragOriginal.clear();marquee=false;draggedHandle=0;
        if(!e.mods.isShiftDown()&&editableBezierHandles()){
            for(int i:{1,2})if(bezierHandlePosition(i).getDistanceFrom(e.position)<=8.f){draggedHandle=i;return;}
        }
        for(size_t i=0;i<pts.size();++i)if(position(pts[i]).getDistanceFrom(e.position)<=9.f){
            if(e.mods.isShiftDown()){
                if(!selection.erase((int)i))selection.insert((int)i);
            }else if(!selection.count((int)i)){selection.clear();selection.insert((int)i);}
            selected=selection.count((int)i)?(int)i:(selection.empty()?-1:*selection.begin());
            dragOriginal=pts;refresh();return;
        }
        if(e.mods.isShiftDown()){
            marquee=true;selectionRect={anchor.x,anchor.y,0.f,0.f};selection.clear();selected=-1;refresh();return;
        }
        selection.clear();selected=-1;
        if(pts.size()>=AudioEngine::maxClipAutomationPoints){refresh();return;}
        const auto r=plot();const double t=quantize(juce::jlimit(0.,1.,(double)(e.position.x-r.getX())/r.getWidth()));
        if(t<=0.||t>=1.){refresh();return;}
        const auto it=std::lower_bound(pts.begin(),pts.end(),t,[](const Point& a,double b){return a.time<b;});
        if(it==pts.end()||std::abs(it->time-t)<1.e-6||(it!=pts.begin()&&std::abs((it-1)->time-t)<1.e-6)){refresh();return;}
        const float v=juce::jlimit(low(),high(),low()+(r.getBottom()-e.position.y)/r.getHeight()*(high()-low()));
        selected=(int)std::distance(pts.begin(),it);pts.insert(it,{t,v,0});selection.insert(selected);dragOriginal=pts;mark();
    }
    void mouseDrag(const juce::MouseEvent& e)override{
        auto& pts=curves[(size_t)channel()].points;
        if(draggedHandle&&editableBezierHandles()){
            auto& a=pts[(size_t)selected];const auto& b=pts[(size_t)selected+1];const auto r=plot();
            const double v=low()+(r.getBottom()-e.position.y)/r.getHeight()*(high()-low());
            const double t=juce::jlimit(0.,1.,(v-a.value)/(b.value-a.value));
            if(draggedHandle==1)a.handle1=std::min(t,a.handle2);else a.handle2=std::max(t,a.handle1);
            mark();return;
        }
        if(marquee){
            selectionRect=juce::Rectangle<float>(anchor,e.position).getIntersection(plot());
            selection.clear();for(size_t i=0;i<pts.size();++i)if(selectionRect.contains(position(pts[i])))selection.insert((int)i);
            selected=selection.empty()?-1:*selection.begin();refresh();return;
        }
        if(selected<0||selection.empty()||dragOriginal.size()!=pts.size())return;
        const auto r=plot();
        double dt=(double)(e.position.x-anchor.x)/r.getWidth();
        const double original=dragOriginal[(size_t)selected].time;dt=quantize(original+dt)-original;
        double lo=-1.,hi=1.;float vlo=low()-high(),vhi=high()-low();
        for(int i:selection){
            const auto& p=dragOriginal[(size_t)i];
            vlo=std::max(vlo,low()-p.value);vhi=std::min(vhi,high()-p.value);
            if(i==0||i+1==(int)pts.size()){lo=hi=0.;continue;}
            if(!selection.count(i-1))lo=std::max(lo,std::min(0.,dragOriginal[(size_t)i-1].time+1.e-6-p.time));
            if(!selection.count(i+1))hi=std::min(hi,std::max(0.,dragOriginal[(size_t)i+1].time-1.e-6-p.time));
        }
        dt=juce::jlimit(lo,hi,dt);
        const float dv=juce::jlimit(vlo,vhi,-(e.position.y-anchor.y)/r.getHeight()*(high()-low()));
        for(int i:selection){auto& p=pts[(size_t)i];const auto& old=dragOriginal[(size_t)i];p.time=old.time+dt;p.value=juce::jlimit(low(),high(),old.value+dv);}
        mark();
    }
    void mouseUp(const juce::MouseEvent&)override{marquee=false;draggedHandle=0;dragOriginal.clear();refresh();}
};

bool applyClipAutomation(const std::set<AudioKey>& keys,const std::array<AudioEngine::ClipAutomationPtr,2>& curves,
                         const std::array<bool,2>& dirty){
    if(pendingEdit||keys.empty())return false;
    for(size_t i=0;i<2;++i)if(dirty[i]&&curves[i]&&!AudioEngine::validClipAutomation(*curves[i],i==1))return false;
    std::map<int,std::vector<AudioClip>> before,after;
    for(const auto& key:keys){
        if(key.first<0||key.first>=owner.getAudioTrackCount()||lockedMember(audioGroupKey(key.second)))return false;
        if(!after.count(key.first)){before[key.first]=owner.audioEngine.getArrangementAudioClips(key.first);after[key.first]=before.at(key.first);}
        auto& clips=after.at(key.first);
        auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==key.second;});
        if(it==clips.end())return false;
        if(dirty[0])it->gainAutomation=curves[0];
        if(dirty[1])it->panAutomation=curves[1];
        if(!AudioEngine::validAudioClip(*it))return false;
    }
    beginArrangementEdit();std::vector<int> published;
    for(const auto& lane:after){
        if(!owner.audioEngine.replaceArrangementAudioClips(lane.first,lane.second)){
            for(int track:published){owner.audioEngine.replaceArrangementAudioClips(track,before.at(track));refreshAudio(track);}
            finishArrangementEdit();return false;
        }
        published.push_back(lane.first);refreshAudio(lane.first);
    }
    finishArrangementEdit();owner.repaint();repaint();return true;
}
bool showClipAutomation(const std::set<AudioKey>& keys){
    if(keys.empty()||pendingEdit)return false;
    for(const auto& key:keys)if(lockedMember(audioGroupKey(key.second)))return false;
    AudioEngine::ClipAutomationPtr gain,pan;
    // A multi-clip editor starts neutral. A project grid is only meaningful
    // for clips with the same duration and grid-relative start position.
    double grid=0.,origin=0.;bool first=true,compatible=true;
    const double seconds=getLibertySnapSeconds(owner.tempoBpm);
    for(const auto& key:keys){
        bool found=false;
        for(const auto& clip:owner.audioEngine.getArrangementAudioClips(key.first))if(clip.id==key.second){
            found=true;
            if(keys.size()==1){gain=clip.gainAutomation;pan=clip.panAutomation;}
            if(seconds>0.&&std::isfinite(seconds)&&clip.lengthSeconds>0.){
                const double step=seconds/clip.lengthSeconds;
                const double offset=-std::fmod(clip.startSeconds,seconds)/clip.lengthSeconds;
                if(first){grid=step;origin=offset;}
                else if(std::abs(step-grid)>1.e-8||std::abs(std::remainder(offset-origin,grid))>1.e-8)compatible=false;
            }else compatible=false;
            first=false;break;
        }
        if(!found)return false;
    }
    if(!compatible||!std::isfinite(grid)||grid<1.e-8)grid=origin=0.;
    const auto signature=captureArrangement().signature;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    auto* panel=new ClipAutomationPanel(gain,pan,[safe,keys,signature](const auto& curves,const auto& dirty){
        return safe&&!safe->stopped.load()&&safe->captureArrangement().signature==signature&&safe->applyClipAutomation(keys,curves,dirty);
    },grid,origin);
    juce::DialogWindow::LaunchOptions options;options.dialogTitle=juce::String::fromUTF8("LIBERTY — AUTOMATION DE CLIPS");
    options.dialogBackgroundColour=juce::Colour(0xff101821);options.useNativeTitleBar=false;
    options.escapeKeyTriggersCloseButton=true;options.resizable=false;options.componentToCentreAround=&owner;
    options.content.setOwned(panel);options.launchAsync();return true;
}
bool showAudioClipEditor(juce::Point<int> p){
    const int track=audioLaneAt(p);
    const auto id=audioAt(p);
    if(track<0||id.isEmpty())return false;
    const auto clips=owner.audioEngine.getArrangementAudioClips(track);
    const auto it=std::find_if(clips.begin(),clips.end(),
        [&](const AudioClip& c){return c.id==id;});
    if(it==clips.end())return false;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    auto* panel=new AudioClipEditPanel(*it,[safe,track,id,opened=*it](const AudioClip& values){
        if(!safe)return false;
        if(safe->applyAudioClipEdit(track,id,values,&opened))return true;
        // No-op closes normally, but a conflicting edit requires reopening.
        if(values.clipGain==opened.clipGain&&values.clipPan==opened.clipPan&&values.pitchSemitones==opened.pitchSemitones&&
           values.fadeInSeconds==opened.fadeInSeconds&&values.fadeOutSeconds==opened.fadeOutSeconds&&
           values.reverse==opened.reverse&&values.muted==opened.muted)return true;
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
            juce::String::fromUTF8("Édition du clip audio"),
            juce::String::fromUTF8("Le clip a changé ou les réglages sont invalides. Annulez puis rouvrez son éditeur."));
        return false;
    });
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle=juce::String::fromUTF8("LIBERTY - ÉDITION AUDIO");
    options.dialogBackgroundColour=juce::Colour(0xff101c2b);
    options.useNativeTitleBar=false;
    options.escapeKeyTriggersCloseButton=true;
    options.resizable=false;
    options.componentToCentreAround=&owner;
    options.content.setOwned(panel);
    options.launchAsync();
    return true;
}
// Phase 2.4: exact duration presets share the existing edit/undo path.
static double professionalFadePreset(int choice) noexcept {
    switch(choice){
        case 10:return 0.0;
        case 11:return .010;
        case 12:return .025;
        case 13:return .050;
        case 14:return .100;
        case 15:return .250;
        case 16:return .500;
        case 17:return 1.000;
        default:return -1.0;
    }
}
static void addProfessionalFadeDurations(juce::PopupMenu& menu,double current,double limit,bool cross){
    menu.addSeparator();
    menu.addSectionHeader(juce::String::fromUTF8("DURÉE DU FONDU"));
    menu.addItem(10,cross?juce::String::fromUTF8("Automatique (chevauchement complet)"):
                          juce::String::fromUTF8("Supprimer le fondu"),true,current==0.0);
    for(int choice=11;choice<=17;++choice){
        const double seconds=professionalFadePreset(choice);
        const juce::String label=juce::String((int)std::lround(seconds*1000.0))+" ms";
        menu.addItem(choice,label,seconds<=limit,std::abs(current-seconds)<1.e-8);
    }
}
static void addAdvancedFadeCurves(juce::PopupMenu& menu,int selected){
    juce::PopupMenu advanced;
    const char* names[]={"Logarithmique","Exponentielle progressive","Sinusoïdale","Courbe en S douce","Courbe en S prononcée","Cubique progressive","Cubique rapide"};
    for(int c=3;c<=9;++c)advanced.addItem(100+c,juce::String::fromUTF8(names[c-3]),true,selected==c);
    juce::PopupMenu custom;
    for(int c=LibertyAudioCrossfade::customFirst;c<=LibertyAudioCrossfade::customLast;++c){
        const int percent=(c-20)*10;
        const auto label=(percent>0?juce::String("+"):juce::String())+juce::String(percent)+" %";
        custom.addItem(100+c,label,true,selected==c);
    }
    advanced.addSubMenu(juce::String::fromUTF8("Courbure personnalisée"),custom);
    menu.addSubMenu(juce::String::fromUTF8("Courbes avancées"),advanced);
}
bool applyProfessionalFadeChoice(int track,const juce::String& id,int choice,bool incoming,bool cross){
    if(track<0||id.isEmpty()||lockedMember(audioGroupKey(id)))return false;
    auto current=owner.audioEngine.getArrangementAudioClips(track);
    auto entry=std::find_if(current.begin(),current.end(),[&](const auto& c){return c.id==id;});
    if(entry==current.end())return false;
    if(cross&&entry->autoCrossfadeInEnd<=entry->autoCrossfadeInStart)return false;
    const int curveChoice=(choice>=1&&choice<=3)?choice-1:
        (choice>=103&&choice<=100+LibertyAudioCrossfade::maxCurve?choice-100:-1);
    if(curveChoice>=0){
        int& curve=cross?entry->crossfadeCurve:(incoming?entry->fadeInCurve:entry->fadeOutCurve);
        if(curve==curveChoice&&(!cross||entry->crossfadeOutCurve<0))return false;
        curve=curveChoice;
        if(cross)entry->crossfadeOutCurve=-1;
    }else{
        const double duration=professionalFadePreset(choice);
        const double limit=cross?entry->autoCrossfadeOverlapEnd-entry->autoCrossfadeOverlapStart:entry->lengthSeconds;
        if(duration<0.0||!std::isfinite(limit)||limit<=0.0||duration>limit)return false;
        double& selected=cross?entry->crossfadeDurationSeconds:(incoming?entry->fadeInSeconds:entry->fadeOutSeconds);
        if(std::abs(selected-duration)<1.e-10)return false;
        selected=duration;
    }
    beginArrangementEdit();
    const bool applied=owner.audioEngine.replaceArrangementAudioClips(track,current);
    if(applied){
        operationMessage=curveChoice>=0?juce::String::fromUTF8("Courbe de fondu modifiée"):
            juce::String::fromUTF8("Durée du fondu modifiée");
        owner.repaint();repaint();
    }
    finishArrangementEdit();
    return applied;
}
class CrossfadeStudioPanel final : public juce::Component, private juce::Timer {
public:
    CrossfadeStudioPanel(const AudioClip& left,const AudioClip& right,AudioEngine& liveEngine,std::function<bool(const AudioClip&)> callback)
        : original(right),leftClip(left),live(liveEngine),apply(std::move(callback)),limit(right.autoCrossfadeOverlapEnd-right.autoCrossfadeOverlapStart)
    {
        setSize(620,640);
        auto initSlider=[&](juce::Slider& s,double lo,double hi,double value,double step,const juce::String& suffix){
            s.setSliderStyle(juce::Slider::LinearHorizontal);s.setRange(lo,hi,step);
            s.setTextBoxStyle(juce::Slider::TextBoxRight,false,86,24);s.setTextValueSuffix(suffix);
            s.setValue(value,juce::dontSendNotification);s.onValueChange=[this]{repaint();};addAndMakeVisible(s);
        };
        initSlider(duration,0,limit,original.autoCrossfadeInEnd-original.autoCrossfadeInStart,.001," s");
        initSlider(center,0,100,original.crossfadeCenter*100,.001," %");
        const char* names[]={"Linéaire","Puissance égale","Courbe en S","Logarithmique","Exponentielle","Sinusoïdale","S douce","S prononcée","Cubique progressive","Cubique rapide","Personnalisée"};
        auto initCurve=[&](juce::ComboBox& combo,juce::Slider& s,int c){
            for(int i=0;i<11;++i)combo.addItem(juce::String::fromUTF8(names[i]),i+1);
            combo.setSelectedId(c>=10?11:c+1,juce::dontSendNotification);
            const double percent=c>=31?c-131:c>=10?(c-20)*10:0;
            initSlider(s,-100,100,percent,1," %");
            s.setEnabled(c>=10);
            combo.onChange=[this,&combo,&s]{s.setEnabled(combo.getSelectedId()==11);repaint();};
            addAndMakeVisible(combo);
        };
        initCurve(incoming,inBias,right.crossfadeCurve);
        initCurve(outgoing,outBias,right.crossfadeOutCurve<0?right.crossfadeCurve:right.crossfadeOutCurve);
        energy.setButtonText(juce::String::fromUTF8("Compensation énergétique"));energy.setToggleState(right.crossfadeEnergy,juce::dontSendNotification);
        energy.onClick=[this]{repaint();};addAndMakeVisible(energy);
        originalView.setButtonText(juce::String::fromUTF8("Comparer au réglage initial (visuel)"));
        originalView.onClick=[this]{repaint();};addAndMakeVisible(originalView);
        presets.addItem(juce::String::fromUTF8("Linéaire"),1);
        presets.addItem(juce::String::fromUTF8("Puissance égale"),2);
        presets.addItem(juce::String::fromUTF8("Transition douce"),3);
        presets.addItem(juce::String::fromUTF8("Entrée rapide"),4);
        presets.addItem(juce::String::fromUTF8("Sortie rapide"),5);
        presets.addItem(juce::String::fromUTF8("Réglage initial"),6);
        presets.setTextWhenNothingSelected(juce::String::fromUTF8("Préréglages de transition"));
        presets.onChange=[this]{
            const int p=presets.getSelectedId();
            if(p==6){
                setCurve(incoming,inBias,original.crossfadeCurve);
                setCurve(outgoing,outBias,original.crossfadeOutCurve<0?original.crossfadeCurve:original.crossfadeOutCurve);
                duration.setValue(original.autoCrossfadeInEnd-original.autoCrossfadeInStart,juce::dontSendNotification);
                center.setValue(original.crossfadeCenter*100,juce::dontSendNotification);
                energy.setToggleState(original.crossfadeEnergy,juce::dontSendNotification);
            }else if(p>=1&&p<=5){
                const int in=p==1?0:p==2?1:p==3?7:p==4?3:4;
                const int out=p==1?0:p==2?1:p==3?7:p==4?4:3;
                setCurve(incoming,inBias,in);setCurve(outgoing,outBias,out);
                energy.setToggleState(p==2,juce::dontSendNotification);
            }
            presets.setSelectedId(0,juce::dontSendNotification);repaint();
        };addAndMakeVisible(presets);
        confirm.setButtonText(juce::String::fromUTF8("APPLIQUER"));cancel.setButtonText(juce::String::fromUTF8("ANNULER"));
        addAndMakeVisible(confirm);addAndMakeVisible(cancel);
        confirm.onClick=[this]{if(apply&&apply(values()))close();};cancel.onClick=[this]{close();};
        // Bounded source overview, not a post-Warp or timeline-aligned waveform.
        overview(left,waveLeft,right.autoCrossfadeOverlapStart,limit);
        overview(right,waveRight,right.autoCrossfadeOverlapStart,limit);
        mappedWarp=left.warp.enabled||right.warp.enabled;
        playA.setButtonText("LECTURE A");playB.setButtonText("LECTURE B");stopPreviewButton.setButtonText("STOP");
        loopPreview.setButtonText(juce::String::fromUTF8("Boucle"));
        for(auto* button:{&playA,&playB,&stopPreviewButton})addAndMakeVisible(*button);
        addAndMakeVisible(loopPreview);
        addAndMakeVisible(signalReport);signalReport.setFont(12.f);
        signalReport.setText(juce::String::fromUTF8("A : initial / B : modifié — préécoute isolée"),juce::dontSendNotification);
        playA.onClick=[this]{startPreview(true);};playB.onClick=[this]{startPreview(false);};
        stopPreviewButton.onClick=[this]{stopPreview();};
        loopPreview.onClick=[this]{stopPreview();};
        adaptivePreview.setButtonText(juce::String::fromUTF8("Corrélation (écoute B)"));
        addAndMakeVisible(adaptivePreview);adaptivePreview.onClick=[this]{stopPreview();if(adaptivePreview.getToggleState())matchRms.setToggleState(false,juce::dontSendNotification);};
        matchRms.setButtonText(juce::String::fromUTF8("A/B à niveau RMS égal"));
        addAndMakeVisible(matchRms);matchRms.onClick=[this]{stopPreview();if(matchRms.getToggleState())adaptivePreview.setToggleState(false,juce::dontSendNotification);};
        savePreset.setButtonText(juce::String::fromUTF8("Mémoriser"));
        loadPreset.setButtonText(juce::String::fromUTF8("Rappeler"));
        addAndMakeVisible(savePreset);addAndMakeVisible(loadPreset);
        for(int i=1;i<=50;++i)personalSlots.addItem(juce::String::fromUTF8("Personnel ")+juce::String(i),i);
        personalSlots.setSelectedId(1,juce::dontSendNotification);addAndMakeVisible(personalSlots);
        snapZero.setButtonText(juce::String::fromUTF8("Aligner sur zéro stéréo"));
        snapZero.setEnabled(false);addAndMakeVisible(snapZero);
        snapZero.onClick=[this]{
            const auto current=values();
            if(zeroCenter<0.||current.crossfadeCurve!=zeroValues.crossfadeCurve||
               current.crossfadeOutCurve!=zeroValues.crossfadeOutCurve||
               current.crossfadeDurationSeconds!=zeroValues.crossfadeDurationSeconds||
               current.crossfadeCenter!=zeroValues.crossfadeCenter||
               current.crossfadeEnergy!=zeroValues.crossfadeEnergy){
                signalReport.setText(juce::String::fromUTF8("Relancez la lecture B pour actualiser le passage par zéro."),juce::dontSendNotification);return;
            }
            stopPreview();center.setValue(zeroCenter*100.,juce::sendNotificationSync);
            zeroCenter=-1.;snapZero.setEnabled(false);
            signalReport.setText(juce::String::fromUTF8("Position ajustée : relancez B pour vérifier le résultat."),juce::dontSendNotification);
        };
        savePreset.onClick=[this]{storePersonalPreset();};
        exportPreset.setButtonText(juce::String::fromUTF8("Exporter"));
        importPreset.setButtonText(juce::String::fromUTF8("Importer"));
        addAndMakeVisible(exportPreset);addAndMakeVisible(importPreset);
        exportPreset.onClick=[this]{choosePresetFile(true);};importPreset.onClick=[this]{choosePresetFile(false);};
        loadPreset.onClick=[this]{restorePersonalPreset();};
        if(mappedWarp)signalReport.setText(juce::String::fromUTF8("Warp : aperçu avec cache existant si disponible"),juce::dontSendNotification);
    }
    ~CrossfadeStudioPanel()override{stopPreview();}
    AudioClip values()const{
        auto c=original;
        c.crossfadeCurve=selected(incoming,inBias);c.crossfadeOutCurve=selected(outgoing,outBias);
        c.crossfadeCenter=center.getValue()/100.;c.crossfadeEnergy=energy.getToggleState();
        c.crossfadeDurationSeconds=duration.getValue()>=limit-1.e-9?0.0:juce::jlimit(juce::jmin(.01,limit),limit,duration.getValue());
        return c;
    }
    void resized()override{
        duration.setBounds(150,202,450,26);center.setBounds(150,234,450,26);
        incoming.setBounds(150,266,210,26);inBias.setBounds(368,266,232,26);
        outgoing.setBounds(150,298,210,26);outBias.setBounds(368,298,232,26);
        energy.setBounds(18,334,280,28);originalView.setBounds(18,366,400,28);
        importPreset.setBounds(330,334,130,28);exportPreset.setBounds(470,334,130,28);
        presets.setBounds(18,402,300,28);
        personalSlots.setBounds(330,402,270,28);
        playA.setBounds(18,466,108,28);playB.setBounds(136,466,108,28);
        stopPreviewButton.setBounds(254,466,80,28);loopPreview.setBounds(350,466,120,28);
        signalReport.setBounds(18,500,584,42);
        matchRms.setBounds(18,548,290,28);
        savePreset.setBounds(326,548,130,28);loadPreset.setBounds(466,548,134,28);
        adaptivePreview.setBounds(414,366,186,28);
        snapZero.setBounds(18,590,210,32);
        cancel.setBounds(342,590,120,32);confirm.setBounds(480,590,120,32);
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101c2b));g.setColour(juce::Colour(0xffe9f6ff));
        g.setFont(15.f);
        g.drawText(juce::String::fromUTF8(mappedWarp?"Sources — repères Warp (aperçu)":"Sources — chevauchement sur la timeline"),18,8,584,22,juce::Justification::centredLeft);
        auto wave=[&](const std::array<float,160>& w,int y,juce::Colour colour){
            g.setColour(juce::Colour(0xff182f42));g.fillRect(18,y,584,28);
            g.setColour(colour);
            for(size_t i=0;i<w.size();++i){const float x=18.f+584.f*float(i)/float(w.size());g.drawVerticalLine((int)x,y+14.f-13.f*w[i],y+14.f+13.f*w[i]);}
        };
        wave(waveLeft,32,juce::Colour(0xffffd48f));wave(waveRight,64,juce::Colour(0xff69c6ef));
        const auto v=originalView.getToggleState()?original:values();
        const int out=v.crossfadeOutCurve<0?v.crossfadeCurve:v.crossfadeOutCurve;
        const double len=v.crossfadeDurationSeconds>0?v.crossfadeDurationSeconds:limit;
        const double start=v.crossfadeCenter*(limit-len);
        g.setColour(juce::Colour(0xff182f42));g.fillRect(18,98,584,88);
        for(bool in:{false,true}){
            juce::Path path;
            for(int i=0;i<=200;++i){
                const double p=juce::jlimit(0.,1.,(limit*i/200.-start)/juce::jmax(1.e-9,len));
                const double gain=LibertyAudioCrossfade::studioLevel(in?v.crossfadeCurve:out,v.crossfadeEnergy?(in?out:v.crossfadeCurve):-1,p,in);
                const float x=18.f+584.f*i/200.f,y=185.f-86.f*(float)gain;
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            g.setColour(in?juce::Colour(0xff69c6ef):juce::Colour(0xffffd48f));g.strokePath(path,juce::PathStrokeType(2.f));
        }
        g.setColour(juce::Colour(0xffe9f6ff));
        g.drawText(juce::String::fromUTF8("Durée"),18,202,125,26,juce::Justification::centredLeft);
        g.drawText(juce::String::fromUTF8("Position"),18,234,125,26,juce::Justification::centredLeft);
        g.drawText(juce::String::fromUTF8("Entrée"),18,266,125,26,juce::Justification::centredLeft);
        g.drawText(juce::String::fromUTF8("Sortie"),18,298,125,26,juce::Justification::centredLeft);
        const double step=LibertyAudioCrossfade::studioGainStep(v.crossfadeCurve,out,v.crossfadeEnergy,
            (int)juce::jlimit(2.,4096.,len*48000.));
        g.setColour(step>.08?juce::Colour(0xffffb46b):juce::Colour(0xffa9c9dd));
        g.drawText(juce::String::fromUTF8(step>.08?"Pente rapide — risque de clic à vérifier":"Pente de gain contrôlée (indicateur théorique)"),18,436,584,22,juce::Justification::centredLeft);
    }
    void mouseDown(const juce::MouseEvent& e)override{dragGraph(e);}
    void mouseDrag(const juce::MouseEvent& e)override{dragGraph(e);}
private:
    juce::File personalPresetFile()const{
        const int slot=juce::jlimit(1,50,personalSlots.getSelectedId());
        const auto dir=juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("Liberty Music Software").getChildFile("Liberty DAW");
        // Slot 1 retains the previous single-slot file, without migration.
        return dir.getChildFile(slot==1?juce::String("CrossfadeStudioPreset.xml"):
            juce::String("CrossfadeStudioPreset-")+juce::String(slot)+".xml");
    }
    bool writePreset(const juce::File& file){
        const auto c=values();juce::XmlElement xml("CrossfadeStudioPreset");
        xml.setAttribute("version",1);xml.setAttribute("incoming",c.crossfadeCurve);
        xml.setAttribute("outgoing",c.crossfadeOutCurve);xml.setAttribute("center",c.crossfadeCenter);
        xml.setAttribute("energy",c.crossfadeEnergy);xml.setAttribute("duration",c.crossfadeDurationSeconds);
        return file.getParentDirectory().createDirectory().wasOk()&&file.replaceWithText(xml.toString());
    }
    void storePersonalPreset(){
        const bool ok=writePreset(personalPresetFile());
        signalReport.setText(juce::String::fromUTF8(ok?"Préréglage personnel mémorisé.":"Impossible de mémoriser le préréglage."),juce::dontSendNotification);
    }
    void restorePersonalPreset(){readPreset(personalPresetFile());}
    void choosePresetFile(bool exporting){
        if(presetChooser)return;
        stopPreview();
        presetChooser=std::make_unique<juce::FileChooser>(
            juce::String::fromUTF8(exporting?"Exporter un préréglage":"Importer un préréglage"),
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),"*.xml");
        const int flags=exporting?(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting):
            (juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles);
        juce::Component::SafePointer<CrossfadeStudioPanel> safe(this);
        presetChooser->launchAsync(flags,[safe,exporting](const juce::FileChooser& chooser){
            if(!safe)return;
            const auto file=chooser.getResult();
            if(file!=juce::File{}){
                if(exporting){
                    const bool ok=safe->writePreset(file.withFileExtension(".xml"));
                    safe->signalReport.setText(juce::String::fromUTF8(ok?"Préréglage exporté.":"Échec de l'exportation."),juce::dontSendNotification);
                }else safe->readPreset(file);
            }
            // Release the chooser after its callback returns.
            juce::MessageManager::callAsync([safe]{if(safe)safe->presetChooser.reset();});
        });
    }
    void readPreset(const juce::File& file){
        if(!file.existsAsFile()||file.getSize()>65536){
            signalReport.setText(juce::String::fromUTF8("Fichier de préréglage absent ou trop volumineux."),juce::dontSendNotification);return;
        }
        const auto xml=juce::XmlDocument::parse(file);
        if(!xml||!xml->hasTagName("CrossfadeStudioPreset")||xml->getIntAttribute("version")!=1){
            signalReport.setText(juce::String::fromUTF8("Aucun préréglage personnel valide."),juce::dontSendNotification);return;
        }
        const int in=xml->getIntAttribute("incoming",-1),out=xml->getIntAttribute("outgoing",-1);
        const double pos=xml->getDoubleAttribute("center",-1.),len=xml->getDoubleAttribute("duration",-1.);
        if(!LibertyAudioCrossfade::validPreset(in,out,pos,len)){
            signalReport.setText(juce::String::fromUTF8("Paramètres du préréglage invalides."),juce::dontSendNotification);return;
        }
        stopPreview();setCurve(incoming,inBias,in);setCurve(outgoing,outBias,out);
        center.setValue(pos*100.,juce::dontSendNotification);
        duration.setValue(len>0?juce::jmin(len,limit):limit,juce::dontSendNotification);
        energy.setToggleState(xml->getBoolAttribute("energy"),juce::dontSendNotification);
        repaint();signalReport.setText(juce::String::fromUTF8("Préréglage personnel rappelé."),juce::dontSendNotification);
    }
    void stopPreview(){
        stopTimer();
        if(previewAttached){live.getDeviceManager().removeAudioCallback(&previewPlayer);previewAttached=false;}
        previewPlayer.setSource(nullptr);previewSource.reset();
    }
    void timerCallback()override{
        auto* device=live.getDeviceManager().getCurrentAudioDevice();
        if(!device||live.isPlaying()||std::abs(device->getCurrentSampleRate()-previewRate)>1.e-3||
           (!previewLoop&&juce::Time::getMillisecondCounterHiRes()>=previewDeadline))stopPreview();
    }
    void startPreview(bool initial){
        stopPreview();zeroCenter=-1.;snapZero.setEnabled(false);
        auto report=[this](const juce::String& s){signalReport.setText(s,juce::dontSendNotification);};
        auto* device=live.getDeviceManager().getCurrentAudioDevice();
        if(!device||live.isPlaying()){report(juce::String::fromUTF8("Arrêtez le transport avant la préécoute."));return;}
        const double rate=device->getCurrentSampleRate();
        if(rate<8000||rate>192000){report(juce::String::fromUTF8("Fréquence audio non prise en charge."));return;}
        try{
            auto left=leftClip,right=initial?original:values();
            const double origin=left.startSeconds;
            left.startSeconds-=origin;right.startSeconds-=origin;
            const double end=right.startSeconds+right.lengthSeconds;
            const double overlap=original.autoCrossfadeOverlapStart-origin;

            // Start the isolated real callback at the requested timeline sample.
            // The project itself is never sought, trimmed or republished.
            const double from=juce::jmax(0.,overlap-.1),until=juce::jmin(end,overlap+limit+.1);
            if(until-from>12.||until<=from){report(juce::String::fromUTF8("Durée de préécoute maximale : 12 secondes."));return;}
            const double firstSample=std::floor(from*rate);
            const double seek=firstSample/rate;
            const int frames=(int)std::ceil(until*rate-firstSample);
            if(frames<2)return;
            auto renderer=std::make_unique<AudioEngine>();
            auto renderWindow=[&](juce::AudioBuffer<float>& destination){
                double position=seek;
                return renderer->renderOfflineForTesting(destination,rate,256,mappedWarp,
                    [](AudioEngine& engine,int offset,void* context){
                        if(offset==0)engine.setCurrentTimeSeconds(*static_cast<double*>(context));
                    },&position);
            };
            juce::AudioBuffer<float> excerpt(2,frames);
            if(!renderer->replaceArrangementAudioClips(0,{left,right})||
               !renderWindow(excerpt)){
                report(juce::String::fromUTF8("Échec du rendu de préécoute."));return;
            }
            const int count=frames;
            const auto l=LibertyAudioCrossfade::measureSignal(excerpt.getReadPointer(0),count);
            const auto r=LibertyAudioCrossfade::measureSignal(excerpt.getReadPointer(1),count);
            if(!std::isfinite(l.peak)||!std::isfinite(r.peak)){report(juce::String::fromUTF8("Signal invalide."));return;}
            // Measure source correlation with independent engine renders, excluding
            // the automatic crossfade but retaining manual clip processing.
            double correlation=0.;
            juce::AudioBuffer<float> a(2,frames),b(2,frames);
            if(renderer->replaceArrangementAudioClips(0,{left})&&renderWindow(a)&&
               renderer->replaceArrangementAudioClips(0,{right})&&renderWindow(b)){
                const int start=juce::jlimit(0,frames-1,(int)std::ceil((overlap-seek)*rate));
                const int n=juce::jlimit(1,frames-start,(int)std::floor(limit*rate));
                correlation=.5*(LibertyAudioCrossfade::signalCorrelation(a.getReadPointer(0,start),b.getReadPointer(0,start),n)+
                    LibertyAudioCrossfade::signalCorrelation(a.getReadPointer(1,start),b.getReadPointer(1,start),n));
            }

            const double rms=std::sqrt(.5*(l.rms*l.rms+r.rms*r.rms));
            double matchingGain=1.;
            if(matchRms.getToggleState()){
                // Render the other variant on the same sample window and use
                // the quieter RMS target, constrained by both peak ceilings.
                auto other=initial?values():original;other.startSeconds-=origin;
                juce::AudioBuffer<float> comparison(2,frames);
                if(!renderer->replaceArrangementAudioClips(0,{left,other})||!renderWindow(comparison)){
                    report(juce::String::fromUTF8("Comparaison RMS indisponible."));return;
                }
                const auto cl=LibertyAudioCrossfade::measureSignal(comparison.getReadPointer(0),frames);
                const auto cr=LibertyAudioCrossfade::measureSignal(comparison.getReadPointer(1),frames);
                const double otherRms=std::sqrt(.5*(cl.rms*cl.rms+cr.rms*cr.rms));
                const double peak=juce::jmax(l.peak,r.peak),otherPeak=juce::jmax(cl.peak,cr.peak);
                if(!std::isfinite(otherRms)||!std::isfinite(otherPeak)||rms<=1.e-9||otherRms<=1.e-9){
                    report(juce::String::fromUTF8("Comparaison RMS impossible : signal silencieux ou invalide."));return;
                }
                const double target=std::min({rms,otherRms,peak>0.? .95*rms/peak:rms,
                    otherPeak>0.? .95*otherRms/otherPeak:otherRms});
                matchingGain=LibertyAudioCrossfade::auditionMatchGain(rms,target,peak);
                if(initial)rmsB=otherRms;else rmsA=otherRms;
            }
            if(initial)rmsA=rms;else rmsB=rms;
            const double len=right.crossfadeDurationSeconds>0?juce::jlimit(juce::jmin(.01,limit),limit,right.crossfadeDurationSeconds):limit;
            const double midpoint=overlap+right.crossfadeCenter*(limit-len)+len*.5;
            const int mid=juce::jlimit(0,count-1,(int)std::llround((midpoint-seek)*rate));
            const int zero=LibertyAudioCrossfade::nearestStereoZero(excerpt.getReadPointer(0),excerpt.getReadPointer(1),count,mid,(int)(rate*.01));
            juce::String info=juce::String(initial?"A":"B")+" | RMS "+juce::String(LibertyAudioCrossfade::rmsDb(rms),1)+" dBFS | "+
                juce::String::fromUTF8("Crête ")+juce::String(juce::jmax(l.peak,r.peak),3)+
                " | Corr. "+juce::String(correlation,2);
            info+="\n"+juce::String::fromUTF8("Saut max. ")+juce::String(juce::jmax(l.maxStep,r.maxStep),3);
            if(!initial&&zero>=0&&limit-len>1.e-9){
                const double candidate=right.crossfadeCenter+(zero-mid)/(rate*(limit-len));
                if(candidate>=0.&&candidate<=1.){
                    zeroCenter=candidate;zeroValues=values();snapZero.setEnabled(true);
                }
            }
            if(zero>=0)info+=" | "+juce::String::fromUTF8("Zéro stéréo : ")+juce::String((zero-mid)*1000./rate,2)+" ms";
            if(correlation<-.7)info+=" | "+juce::String::fromUTF8("Risque de phase");
            if(matchRms.getToggleState())info+=" | RMS "+juce::String(LibertyAudioCrossfade::rmsDb(matchingGain),1)+" dB";
            if(rmsA>=0&&rmsB>=0)info+=" | B/A "+juce::String(LibertyAudioCrossfade::rmsDb(rmsB)-LibertyAudioCrossfade::rmsDb(rmsA),1)+" dB";
            report(info);
            // Protect audition boundaries without changing the measured signal.
            const int ramp=juce::jmin(count/2,(int)(rate*.005));
            if(ramp>0){excerpt.applyGainRamp(0,ramp,0.f,1.f);excerpt.applyGainRamp(count-ramp,ramp,1.f,0.f);}
            if(!initial&&adaptivePreview.getToggleState()&&!matchRms.getToggleState()&&right.crossfadeEnergy){
                const int outgoingCurve=right.crossfadeOutCurve<0?right.crossfadeCurve:right.crossfadeOutCurve;
                const double fadeStart=overlap+right.crossfadeCenter*(limit-len);
                for(int i=0;i<count;++i){
                    const double t=seek+i/rate;
                    if(t<fadeStart||t>fadeStart+len)continue;
                    const double p=juce::jlimit(0.,1.,(t-fadeStart)/juce::jmax(1.e-9,len));
                    const double gi=LibertyAudioCrossfade::studioLevel(right.crossfadeCurve,outgoingCurve,p,true);
                    const double go=LibertyAudioCrossfade::studioLevel(outgoingCurve,right.crossfadeCurve,p,false);
                    const float g=(float)LibertyAudioCrossfade::correlationAttenuation(gi,go,correlation);
                    for(int ch=0;ch<2;++ch)excerpt.setSample(ch,i,excerpt.getSample(ch,i)*g);
                }
                report(info+" | "+juce::String::fromUTF8("Écoute corrigée"));
            }
            const double peak=juce::jmax(l.peak,r.peak);
            if(matchRms.getToggleState())excerpt.applyGain((float)matchingGain);
            else if(peak>.95)excerpt.applyGain((float)(.95/peak));
            previewSource=std::make_unique<juce::MemoryAudioSource>(excerpt,true);
            previewLoop=loopPreview.getToggleState();previewSource->setLooping(previewLoop);
            previewRate=rate;previewDeadline=juce::Time::getMillisecondCounterHiRes()+1000.*count/rate;
            previewPlayer.setSource(previewSource.get());
            live.getDeviceManager().addAudioCallback(&previewPlayer);previewAttached=true;startTimer(30);
        }catch(...){stopPreview();report(juce::String::fromUTF8("Préécoute indisponible."));}
    }
    void dragGraph(const juce::MouseEvent& e){
        if(!juce::Rectangle<int>(18,98,584,88).contains(e.getPosition()))return;
        const auto v=values();const double len=v.crossfadeDurationSeconds>0?v.crossfadeDurationSeconds:limit;
        if(limit-len<1.e-9)return;
        const double pos=(e.position.x-18.)/584.*limit;
        center.setValue(100.*juce::jlimit(0.,1.,(pos-len*.5)/(limit-len)),juce::sendNotificationSync);
    }
    static void setCurve(juce::ComboBox& box,juce::Slider& bias,int curve){
        box.setSelectedId(curve>=10?11:curve+1,juce::dontSendNotification);
        bias.setValue(curve>=31?curve-131:curve>=10?(curve-20)*10:0,juce::dontSendNotification);
        bias.setEnabled(curve>=10);
    }
    static int selected(const juce::ComboBox& c,const juce::Slider& s){return c.getSelectedId()==11?131+(int)std::lround(s.getValue()):juce::jmax(0,c.getSelectedId()-1);}
    static void overview(const AudioClip& c,std::array<float,160>& w,double start,double span){
        if(!c.sourceBuffer||c.sourceSampleRate<=0)return;
        const int n=c.sourceBuffer->getNumSamples();
        if(n<1)return;
        for(size_t i=0;i<w.size();++i)for(int k=0;k<64;++k){
            const double local=start+span*(double(i)+double(k)/64.)/w.size()-c.startSeconds+c.offsetSeconds;
            double source=local*c.sourceSampleRate*std::pow(2.,c.pitchSemitones/12.);
            double lo=c.trimStartFraction*n,hi=c.trimEndFraction*n;
            if(c.warp.enabled&&c.warp.count>=2){
                int m=0;
                while(m<c.warp.count-2&&local>c.warp.target[(size_t)m+1])++m;
                const double t0=c.warp.target[(size_t)m],t1=c.warp.target[(size_t)m+1];
                const double p=juce::jlimit(0.,1.,(local-t0)/juce::jmax(1.e-9,t1-t0));
                source=(c.warp.source[(size_t)m]+p*(c.warp.source[(size_t)m+1]-c.warp.source[(size_t)m]))*c.sourceSampleRate;
                lo=0.;hi=n;
            }
            if(source<0||source>=hi-lo)continue;
            const double index=c.reverse?hi-1.-source:lo+source;
            const int j=juce::jlimit(0,n-1,(int)std::floor(index));
            for(int ch=0;ch<juce::jmin(2,c.sourceBuffer->getNumChannels());++ch)
                w[i]=juce::jmax(w[i],juce::jmin(1.f,std::abs(c.sourceBuffer->getSample(ch,j))));
        }
    }
    void close(){if(auto* window=findParentComponentOfClass<juce::DialogWindow>())window->exitModalState(0);}
    AudioClip original,leftClip;AudioEngine& live;std::function<bool(const AudioClip&)> apply;double limit;
    juce::AudioSourcePlayer previewPlayer;std::unique_ptr<juce::MemoryAudioSource> previewSource;
    bool previewAttached=false,previewLoop=false;double previewRate=0.,previewDeadline=0.,rmsA=-1.,rmsB=-1.;
    juce::TextButton playA,playB,stopPreviewButton;juce::ToggleButton loopPreview,matchRms,adaptivePreview;juce::TextButton savePreset,loadPreset,snapZero,importPreset,exportPreset;
    std::unique_ptr<juce::FileChooser> presetChooser;juce::ComboBox personalSlots;juce::Label signalReport;
    double zeroCenter=-1.;AudioClip zeroValues;
    std::array<float,160> waveLeft{},waveRight{};
    bool mappedWarp=false;
    juce::Slider duration,center,inBias,outBias;juce::ComboBox incoming,outgoing,presets;
    juce::ToggleButton energy,originalView;juce::TextButton confirm,cancel;
};
bool openCrossfadeStudio(int track,const juce::String& id){
    const auto clips=owner.audioEngine.getArrangementAudioClips(track);
    const auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==id;});
    if(it==clips.end()||it->autoCrossfadeInEnd<=it->autoCrossfadeInStart)return false;
    const auto left=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id!=id&&
        c.autoCrossfadeOutStart==it->autoCrossfadeInStart&&c.autoCrossfadeOutEnd==it->autoCrossfadeInEnd;});
    if(left==clips.end())return false;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    auto* panel=new CrossfadeStudioPanel(*left,*it,owner.audioEngine,[safe,track,id,opened=*it](const AudioClip& v){
        if(!safe)return false;
        auto current=safe->owner.audioEngine.getArrangementAudioClips(track);
        auto entry=std::find_if(current.begin(),current.end(),[&](const auto& c){return c.id==id;});
        if(entry==current.end()||entry->autoCrossfadeOverlapStart!=opened.autoCrossfadeOverlapStart||
           entry->autoCrossfadeOverlapEnd!=opened.autoCrossfadeOverlapEnd||
           entry->crossfadeCurve!=opened.crossfadeCurve||entry->crossfadeOutCurve!=opened.crossfadeOutCurve||
           entry->crossfadeCenter!=opened.crossfadeCenter||entry->crossfadeEnergy!=opened.crossfadeEnergy||
           entry->crossfadeDurationSeconds!=opened.crossfadeDurationSeconds)return false;
        safe->beginArrangementEdit();
        entry->crossfadeCurve=v.crossfadeCurve;entry->crossfadeOutCurve=v.crossfadeOutCurve;
        entry->crossfadeCenter=v.crossfadeCenter;entry->crossfadeEnergy=v.crossfadeEnergy;
        entry->crossfadeDurationSeconds=v.crossfadeDurationSeconds;
        const bool ok=safe->owner.audioEngine.replaceArrangementAudioClips(track,current);
        safe->finishArrangementEdit();
        if(ok){safe->owner.repaint();safe->repaint();}
        return ok;
    });
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle=juce::String::fromUTF8("LIBERTY — CROSSFADE STUDIO");
    options.dialogBackgroundColour=juce::Colour(0xff101c2b);options.useNativeTitleBar=false;
    options.escapeKeyTriggersCloseButton=true;options.resizable=false;options.componentToCentreAround=&owner;
    options.content.setOwned(panel);options.launchAsync();return true;
}
bool showAudioCrossfadeMenu(juce::Point<int> p){
    const auto hit=crossfadeAt(p);
    if(hit.first<0)return false;
    const auto clips=owner.audioEngine.getArrangementAudioClips(hit.first);
    const auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==hit.second;});
    if(it==clips.end())return false;
    juce::PopupMenu menu;
    menu.addItem(999,juce::String::fromUTF8("Ouvrir CROSSFADE STUDIO…"));
    menu.addSeparator();
    menu.addSectionHeader(juce::String::fromUTF8("COURBE DE FONDU CROISÉ"));
    menu.addItem(1,juce::String::fromUTF8("Linéaire"),true,it->crossfadeCurve==0);
    menu.addItem(2,juce::String::fromUTF8("Puissance égale"),true,it->crossfadeCurve==1);
    menu.addItem(3,juce::String::fromUTF8("Courbe en S"),true,it->crossfadeCurve==2);
    addAdvancedFadeCurves(menu,it->crossfadeCurve);
    addProfessionalFadeDurations(menu,it->crossfadeDurationSeconds,
        it->autoCrossfadeOverlapEnd-it->autoCrossfadeOverlapStart,true);
    const auto screen=localPointToGlobal(p);
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screen.x,screen.y,1,1}),
                       [safe,track=hit.first,id=hit.second](int choice){
        if(safe){if(choice==999)safe->openCrossfadeStudio(track,id);else safe->applyProfessionalFadeChoice(track,id,choice,true,true);}
    });
    return true;
}
bool showAudioManualFadeMenu(juce::Point<int> p){
    const int handle=audioFadeHandleAt(p);
    if(handle!=8 && handle!=9)return false;
    const int track=audioLaneAt(p);
    const auto id=audioAt(p);
    if(track<0 || id.isEmpty())return false;
    const auto clips=owner.audioEngine.getArrangementAudioClips(track);
    const auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==id;});
    if(it==clips.end())return false;
    const bool incoming=handle==8;
    const int curve=incoming?it->fadeInCurve:it->fadeOutCurve;
    juce::PopupMenu menu;
    menu.addSectionHeader(incoming?juce::String::fromUTF8("COURBE DE FONDU D’ENTRÉE")
                                  :juce::String::fromUTF8("COURBE DE FONDU DE SORTIE"));
    menu.addItem(1,juce::String::fromUTF8("Linéaire"),true,curve==0);
    menu.addItem(2,juce::String::fromUTF8("Exponentielle"),true,curve==1);
    menu.addItem(3,juce::String::fromUTF8("Courbe en S"),true,curve==2);
    addAdvancedFadeCurves(menu,curve);
    addProfessionalFadeDurations(menu,incoming?it->fadeInSeconds:it->fadeOutSeconds,it->lengthSeconds,false);
    const auto screen=localPointToGlobal(p);
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screen.x,screen.y,1,1}),
                       [safe,track,id,incoming](int choice){
        if(safe)safe->applyProfessionalFadeChoice(track,id,choice,incoming,false);
    });
    return true;
}
void refreshAudio(int track){
    if(!owner.audioEngine.hasAudioFile(track)){
        owner.trackSourceFiles[(size_t)track]=juce::File{};owner.pendingAudioFileNames[(size_t)track].clear();
        owner.pendingAudioLengths[(size_t)track]=0;owner.pendingAudioStartSeconds[(size_t)track]=0;owner.pendingAudioWarpStates[(size_t)track]={};
    }
    owner.rebuildWaveformCache(track);owner.repaint();repaint();
}
void paintAudioSelection(juce::Graphics& g){
    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(owner.trackHeaderWidth,owner.getArrangeTop(),owner.getWidth()-owner.trackHeaderWidth,owner.getMixerTop()-owner.getArrangeTop());
    for(int t=0;t<owner.getAudioTrackCount();++t)for(const auto& c:owner.audioEngine.getArrangementAudioClips(t)){
        const auto box=audioBounds(t,c).toFloat();
        if(!c.sourceBuffer){g.setColour(juce::Colour(0xff233e55));g.fillRoundedRectangle(box,5);
            g.setColour(juce::Colour(0xffbdefff));g.setFont(11);g.drawText(juce::String::fromUTF8("Région audio vide"),box.toNearestInt().reduced(8),juce::Justification::centredLeft);}
        if(c.muted){g.setColour(juce::Colour(0xff101b2a).withAlpha(.70f));g.fillRoundedRectangle(box,5);
            if(box.getHeight()>44){g.setColour(juce::Colour(0xffbdefff));g.drawText("MUET",box.toNearestInt().reduced(8).withTrimmedTop(18),juce::Justification::centredLeft);}}
        paintPermanentGroup(g,audioGroupKey(c.id),box);
        if(selectedAudio.count({t,c.id})){g.setColour(juce::Colour(0xff63c7e8));g.drawRoundedRectangle(box.reduced(1),5,2);}
    }
}
// Draw after names so the editable grips stay visible; keep them below the title strip.
void paintAudioFadeGrip(juce::Graphics& g,float x,float y)const {
    // Opaque dark halo plus pale ring: visible on every one of Liberty's 32 colours.
    g.setColour(juce::Colour(0xff07121f).withAlpha(.93f));
    g.fillEllipse(x-9.0f,y-9.0f,18.0f,18.0f);
    g.setColour(juce::Colour(0xfff4f9ff));
    g.fillEllipse(x-7.4f,y-7.4f,14.8f,14.8f);
    g.setColour(juce::Colour(0xffffc95e));
    g.fillEllipse(x-5.7f,y-5.7f,11.4f,11.4f);
    g.setColour(juce::Colour(0xff713e0b));
    g.drawEllipse(x-5.7f,y-5.7f,11.4f,11.4f,1.0f);
    // A compact centre mark makes the drag point unambiguous on bright clips.
    g.setColour(juce::Colour(0xff142c43));
    g.fillEllipse(x-1.8f,y-1.8f,3.6f,3.6f);
}
void paintAudioFades(juce::Graphics& g){
    juce::Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(owner.trackHeaderWidth,owner.getArrangeTop(),owner.getWidth()-owner.trackHeaderWidth,owner.getMixerTop()-owner.getArrangeTop());
    for(int t=0;t<owner.getAudioTrackCount();++t)for(const auto& c:owner.audioEngine.getArrangementAudioClips(t)){
        if(!c.sourceBuffer || c.lengthSeconds<=0.0)continue;
        const auto box=audioBounds(t,c).toFloat();
        if(box.getWidth()<=36.0f || box.getHeight()<=32.0f)continue;
        // Derived crossfades are displayed without changing the manual gold grips.
        // Both ramps form an X inside the shared region of two adjacent clips.
        const double pixelsPerSecond=getLibertyTimelinePixelsPerSecond();
        auto drawCrossfade=[&](double from,double until,bool increasing){
            if(from<0.0 || until<=from || pixelsPerSecond<=0.0)return;
            const float x1=juce::jlimit(box.getX(),box.getRight(),
                box.getX()+(float)((from-c.startSeconds)*pixelsPerSecond));
            const float x2=juce::jlimit(box.getX(),box.getRight(),
                box.getX()+(float)((until-c.startSeconds)*pixelsPerSecond));
            if(x2-x1<2.0f)return;
            const float y1=box.getY()+30.0f,y2=box.getBottom()-7.0f;
            g.setColour(juce::Colour(0x1fffcb80));
            g.fillRect(juce::Rectangle<float>(x1,y1,x2-x1,juce::jmax(0.0f,y2-y1)));
            g.setColour(juce::Colour(0xffffd88c));
            juce::Path curve;
            for(int step=0;step<=24;++step){
                const double progress=(double)step/24.0;
                const float x=x1+(float)progress*(x2-x1);
                const int derived=increasing?c.autoCrossfadeInCurve:c.autoCrossfadeOutCurve;
                const int peer=increasing?c.autoCrossfadeInPeer:c.autoCrossfadeOutPeer;
                const float level=(float)LibertyAudioCrossfade::studioLevel(derived<0?c.autoCrossfadeCurve:derived,peer,progress,increasing);
                const float y=y2-level*(y2-y1);
                if(step==0)curve.startNewSubPath(x,y);else curve.lineTo(x,y);
            }
            g.setColour(juce::Colour(0xff0b1b29).withAlpha(.83f));
            g.strokePath(curve,juce::PathStrokeType(3.8f));
            g.setColour(juce::Colour(0xffffd88c));
            g.strokePath(curve,juce::PathStrokeType(2.2f));
        };
        drawCrossfade(c.autoCrossfadeInStart,c.autoCrossfadeInEnd,true);
        drawCrossfade(c.autoCrossfadeOutStart,c.autoCrossfadeOutEnd,false);
        if(c.autoCrossfadeInEnd>c.autoCrossfadeInStart && box.getHeight()>=43){
            const float left=owner.trackHeaderWidth+(float)(c.autoCrossfadeInStart*pixelsPerSecond);
            const float right=owner.trackHeaderWidth+(float)(c.autoCrossfadeInEnd*pixelsPerSecond);
            const float y=box.getBottom()-11.0f;
            if(right-left<15.0f){
                paintAudioFadeGrip(g,(left+right)*0.5f,y);
            }else{
                paintAudioFadeGrip(g,left,y);
                paintAudioFadeGrip(g,right,y);
            }
        }
        const float fi=juce::jlimit(0.0f,box.getWidth(),(float)(box.getWidth()*c.fadeInSeconds/c.lengthSeconds));
        const float fo=juce::jlimit(0.0f,box.getWidth(),(float)(box.getWidth()*c.fadeOutSeconds/c.lengthSeconds));
        const float top=box.getY()+24.0f,bottom=box.getBottom()-5.0f;
        // Use the same normalized gain law as the audio engine.
        auto drawManualFade=[&](float x,float width,int curve,bool incoming){
            if(width<3.0f)return;
            juce::Path line,area;
            const int segments=juce::jmax(2,(int)std::ceil(width/3.0f));
            for(int i=0;i<=segments;++i){
                const float p=(float)i/(float)segments;
                const float gain=(float)LibertyAudioCrossfade::manualFadeLevel(curve,p,incoming);
                const float px=x+p*width;
                const float py=bottom-gain*(bottom-top);
                if(i==0){line.startNewSubPath(px,py);area.startNewSubPath(px,py);}
                else{line.lineTo(px,py);area.lineTo(px,py);}
            }
            area.lineTo(x+width,bottom);
            area.lineTo(x,bottom);
            area.closeSubPath();
            g.setColour(juce::Colour(0x2861c9f2));
            g.fillPath(area);
            if(width>=8.0f){
                g.setColour(juce::Colour(0xff61c9f2).withAlpha(0.32f));
                g.strokePath(area,juce::PathStrokeType(0.8f));
            }
            g.setColour(juce::Colour(0xff0b1b29).withAlpha(.85f));
            g.strokePath(line,juce::PathStrokeType(4.0f));
            g.setColour(juce::Colour(0xffffd88c));
            g.strokePath(line,juce::PathStrokeType(2.4f));
        };
        if(fi>0.0f)drawManualFade(box.getX(),fi,c.fadeInCurve,true);
        if(fo>0.0f)drawManualFade(box.getRight()-fo,fo,c.fadeOutCurve,false);
        // Keep both grips visible when short fades converge at the same pixel.
        const float fadeInX=box.getX()+fi;
        const float fadeOutX=box.getRight()-fo;
        if(std::abs(fadeInX-fadeOutX)<18.0f){
            paintAudioFadeGrip(g,fadeInX,top-5.0f);
            paintAudioFadeGrip(g,fadeOutX,top+5.0f);
        }else{
            paintAudioFadeGrip(g,fadeInX,top);
            paintAudioFadeGrip(g,fadeOutX,top);
        }
    }
}
// Multi-clip actions are staged before publishing anything to the engine.
// Audio source ownership and all non-targeted MIDI note properties are retained.
bool applyGroupClipOperation(int command,double value=0.0){
    if(selectionLocked())return false;
    if((command<=34?(command<20?selectedAudio.size()+selectedClipIds.size()<2:selectedAudio.empty()):selectedAudio.empty()&&selectedClipIds.empty())||pendingEdit)return false;
    if(!std::isfinite(value)||command<0||command>41)return false;
    if((command==40||command==41)&&(selectedAudio.empty()||value<-100.||value>100.))return false;
    if((command==37||command==38)&&(selectedAudio.empty()||value<-60.||value>12.))return false;
    if(command==39&&(selectedClipIds.empty()||value<-48.||value>48.||std::floor(value)!=value))return false;
    if(command>=24&&command<=26&&(value<-60||value>(command==24?12.:0.)))return false;
    if((command==33||command==34)&&(value<-60||value>0))return false;
    if(command==27&&(value<0||value>86400))return false;
    if(command==28&&(value<0||value>LibertyAudioCrossfade::maxCurve||std::floor(value)!=value))return false;
    if(command==29&&(value<0||value>LibertyAudioCrossfade::maxCurve||std::floor(value)!=value))return false;
    if(command==20&&(value<0||value>100||!isLibertySnapEnabled()||getLibertySnapSeconds(owner.tempoBpm)<=0))return false;
    if(command==21&&(!std::isfinite(owner.tempoBpm)||owner.tempoBpm<=0))return false;
    if((command==22||command==23)&&(value<-12||value>12||std::floor(value)!=value))return false;
    if(command==18&&(value<25||value>400))return false;
    if(command==19&&(value<60||value>200||!std::isfinite(owner.tempoBpm)||owner.tempoBpm<=0))return false;
    if(command>=18&&command<=34&&selectedAudio.empty())return false;
    if(command==14&&(value<0||value>86400))return false;
    if(command==15&&(value<-60||value>12))return false;
    if(command==16&&(value<-48||value>48||std::floor(value)!=value))return false;
    if(command==17&&(value<0||value>86400))return false;
    syncActiveClip();
    const auto before=captureArrangement();
    auto midi=before.midi,instruments=before.instruments;
    auto audio=before.audio;
    std::vector<LibertyMidiClipEditing::ClipPosition> positions;
    std::vector<double*> starts;
    std::set<int> touchedAudio;
    bool changed=false,valid=true;
    const bool vertical=command==8||command==9;
    const int laneDelta=command==8?-1:1;
    const bool copying=command==10||command==11;
    const int repeats=command==11?4:1;
    const bool resizing=command==12||command==13;
    const double grid=isLibertySnapEnabled()?getLibertySnapSeconds(owner.tempoBpm):0.0;
    const double step=grid>0?grid:.1;
    const auto resizeLength=[&](double length){
        const double raw=length+(command==12?-step:step);
        return grid>0?std::round(raw/grid)*grid:raw;
    };
    double first=std::numeric_limits<double>::max(),last=0.0;
    auto collectSpan=[&](double start,double length){first=std::min(first,start);last=std::max(last,start+length);};
    auto visitMidi=[&](auto& clips,int laneCount){
        for(auto& clip:clips)if(selectedClipIds.count(clip.id)){
            positions.push_back({clip.startSeconds,clip.lengthSeconds});starts.push_back(&clip.startSeconds);
            collectSpan(clip.startSeconds,clip.lengthSeconds);
            if(vertical){
                const int dest=clip.trackLane+laneDelta;
                if(dest<0||dest>=laneCount)valid=false;
                else {clip.trackLane=dest;changed=true;}
            }
            if(resizing){
                const double length=resizeLength(clip.lengthSeconds);
                if(!std::isfinite(length)||length<.01)valid=false;
                else {changed=changed||length!=clip.lengthSeconds;clip.lengthSeconds=length;clip.userLength=true;}
            }
            if(command==35||command==36){const bool muted=command==35;changed=changed||clip.muted!=muted;clip.muted=muted;}
            if(command==39){
                const int target=(int)value;
                for(const auto& note:clip.notes)if((int)note.pitch+target<0||(int)note.pitch+target>127)valid=false;
                changed=changed||clip.transposeSemitones!=target;clip.transposeSemitones=target;
            }
            if(command==6||command==7||command==16){
                const int delta=command==16?(int)value:(command==6?1:-1);
                for(auto& note:clip.notes){
                    const int pitch=(int)note.pitch+delta;
                    if(pitch<0||pitch>127){valid=false;continue;}
                    changed=changed||pitch!=(int)note.pitch;note.pitch=static_cast<std::uint8_t>(pitch);
                }
            }
        }
    };
    visitMidi(midi,owner.getMidiTrackCount());visitMidi(instruments,owner.getInstrumentTrackCount());
    // Source-peak normalization is intentionally restricted to ordinary
    // unwarped, unpitched clips. Scan the audible source window, not the
    // entire file. No mixer, crossfade or rendered-peak claim is made.
    std::map<AudioKey,double> peaks,sourcePeaks;
    double commonPeak=0.,commonSourcePeak=0.;std::uint64_t scanned=0;
    if(command==25||command==26||command==33||command==34){
        for(int lane=0;lane<(int)audio.size();++lane)
            for(const auto& clip:audio[(size_t)lane])if(selectedAudio.count({lane,clip.id})){
                if(!clip.sourceBuffer||clip.warp.enabled||clip.pitchSemitones!=0.||
                   clip.sourceSampleRate<=0.||clip.muted)return false;
                const int n=clip.sourceBuffer->getNumSamples();
                const double lo=clip.trimStartFraction*n,hi=clip.trimEndFraction*n;
                const double a=clip.offsetSeconds*clip.sourceSampleRate;
                const double b=(clip.offsetSeconds+clip.lengthSeconds)*clip.sourceSampleRate;
                if(!std::isfinite(a)||!std::isfinite(b)||a<0.||a>=hi-lo)return false;
                const double low=clip.reverse?hi-1.-std::min(b,hi-lo):lo+a;
                const double high=clip.reverse?hi-a:lo+std::min(b,hi-lo);
                const int start=juce::jlimit(0,n,(int)std::floor(low));
                const int end=juce::jlimit(start,n,(int)std::ceil(high)+1);
                const int channels=juce::jmin(2,clip.sourceBuffer->getNumChannels());
                scanned+=(std::uint64_t)(end-start)*channels;
                if(scanned>20000000ull||channels<1||end<=start)return false;
                double peak=0.,energy=0.;
                for(int ch=0;ch<channels;++ch){
                    const auto* p=clip.sourceBuffer->getReadPointer(ch);
                    for(int i=start;i<end;++i){
                        if(!std::isfinite(p[i]))return false;
                        peak=std::max(peak,std::abs((double)p[i]));energy+=(double)p[i]*p[i];
                    }
                }
                sourcePeaks[{lane,clip.id}]=peak;
                commonSourcePeak=std::max(commonSourcePeak,peak*clip.clipGain);
                if(command==33||command==34)peak=std::sqrt(energy/(double(channels)*(end-start)));
                if(peak<=1.e-9)return false;
                peaks[{lane,clip.id}]=peak;
                commonPeak=std::max(commonPeak,peak*clip.clipGain);
            }
        if((command==26||command==34)&&commonPeak<=1.e-9)return false;
    }
    std::uint64_t stretchBytes=0;
    for(int lane=0;lane<(int)audio.size();++lane)
        for(auto& clip:audio[(size_t)lane])if(selectedAudio.count({lane,clip.id})){
            positions.push_back({clip.startSeconds,clip.lengthSeconds});starts.push_back(&clip.startSeconds);
            collectSpan(clip.startSeconds,clip.lengthSeconds);
            if(command==20){
                AudioClip replacement;
                if(!owner.audioEngine.prepareQuantizedArrangementClip(clip,grid,value/100.0,replacement))return false;
                clip=std::move(replacement);touchedAudio.insert(lane);changed=true;
            }
            if(command==18||command==19||command==21||command==22||command==23){
                double ratio=command==18?value/100.0:command==19?value/owner.tempoBpm:1.0;
                if(command==21){
                    const auto rhythm=owner.audioEngine.analyseArrangementClipRhythm(clip);
                    if(rhythm.bpm<=0||rhythm.confidence<.8)return false;
                    ratio=rhythm.bpm/owner.tempoBpm;
                }
                // Rendered pitch shift is separate from the legacy varispeed
                // control. Do not combine it with a nonzero existing pitch.
                if((command==22||command==23)&&clip.pitchSemitones!=0)return false;
                const double seconds=clip.lengthSeconds*ratio;
                if(!clip.sourceBuffer||ratio<.25||ratio>4||!std::isfinite(seconds)||seconds<=0)return false;
                const double bytes=seconds*clip.sourceSampleRate*2*sizeof(float);
                if(!std::isfinite(bytes)||bytes>128ull*1024*1024||stretchBytes+bytes>128ull*1024*1024)return false;
                stretchBytes+=static_cast<std::uint64_t>(std::ceil(bytes));
                if(std::abs(ratio-1.0)>1.e-9||((command==22||command==23)&&value!=0)){
                    AudioClip replacement;
                    if(!owner.audioEngine.prepareStretchedArrangementClip(clip,seconds,replacement,(command==22||command==23)?value:0.0,command==23))return false;
                    clip=std::move(replacement);touchedAudio.insert(lane);changed=true;
                }
            }
            if(vertical){
                if(lane+laneDelta<0||lane+laneDelta>=(int)audio.size())valid=false;
            }
            if(resizing){
                const double length=resizeLength(clip.lengthSeconds);
                if(!std::isfinite(length)||length<.01)valid=false;
                else {
                    if(clip.envelopeLengthSeconds<=0)clip.envelopeLengthSeconds=clip.offsetSeconds+clip.lengthSeconds;
                    if(!AudioEngine::cropClipAutomation(clip.gainAutomation,0.,length/clip.lengthSeconds)||!AudioEngine::cropClipAutomation(clip.panAutomation,0.,length/clip.lengthSeconds)){valid=false;continue;}
                    changed=changed||length!=clip.lengthSeconds;clip.lengthSeconds=length;
                    clip.fadeInSeconds=std::min(clip.fadeInSeconds,length);clip.fadeOutSeconds=std::min(clip.fadeOutSeconds,length);
                    touchedAudio.insert(lane);
                }
            }
            if(command==30||command==31||command==35||command==36){
                const bool muted=command==30||command==35;
                changed=changed||clip.muted!=muted;clip.muted=muted;touchedAudio.insert(lane);
            }
            if(command==32){
                // Reverse each selected source without rewriting its samples.
                if(!clip.sourceBuffer||clip.warp.enabled){valid=false;continue;}
                clip.reverse=!clip.reverse;changed=true;touchedAudio.insert(lane);
            }
            if((command>=24&&command<=26)||command==33||command==34){
                const double target=std::pow(10.,value/20.);
                double gain=command==24?target:(command==25||command==33)?target/peaks.at({lane,clip.id}):clip.clipGain*target/commonPeak;
                // Sample-peak ceiling of -1 dBFS for RMS operations; common
                // attenuation in collective mode preserves relative levels.
                constexpr double ceiling=.8912509381337456;
                if(command==33)gain=std::min(gain,ceiling/sourcePeaks.at({lane,clip.id}));
                if(command==34&&commonSourcePeak>1.e-9)gain=clip.clipGain*std::min(target/commonPeak,ceiling/commonSourcePeak);
                if(!std::isfinite(gain)||gain>4.||gain<0.){valid=false;continue;}
                changed=changed||clip.clipGain!=(float)gain;clip.clipGain=(float)gain;touchedAudio.insert(lane);
            }
            if(command==27){
                if(value*2>clip.lengthSeconds){valid=false;continue;}
                changed=changed||clip.fadeInSeconds!=value||clip.fadeOutSeconds!=value;
                clip.fadeInSeconds=clip.fadeOutSeconds=value;touchedAudio.insert(lane);
            }
            if(command==28||command==29){
                auto& curve=command==28?clip.fadeInCurve:clip.fadeOutCurve;
                changed=changed||curve!=(int)value;curve=(int)value;touchedAudio.insert(lane);
            }
            if(command==14||command==17){
                if(value>clip.lengthSeconds){valid=false;continue;}
                auto& fade=command==14?clip.fadeInSeconds:clip.fadeOutSeconds;
                changed=changed||fade!=value;fade=value;touchedAudio.insert(lane);
            }
            if(command==40||command==41){
                const float pan=(float)(value/100.0);
                const float next=command==40?pan:juce::jlimit(-1.f,1.f,clip.clipPan+pan);
                changed=changed||next!=clip.clipPan;clip.clipPan=next;touchedAudio.insert(lane);
            }
            if(command==4||command==5||command==15||command==37||command==38){
                const float factor=(command==15||command==37||command==38)?(float)std::pow(10.0,value/20.0):(command==4?1.41253754f:0.70794578f);
                const float gain=command==37?factor:clip.clipGain*factor;
                if(gain>4.f||!std::isfinite(gain)){valid=false;continue;}
                changed=changed||gain!=clip.clipGain;clip.clipGain=gain;touchedAudio.insert(lane);
            }
            if(command==6||command==7||command==16){
                const double delta=command==16?value:(command==6?1.0:-1.0);
                clip.pitchSemitones+=delta;
                changed=changed||delta!=0;touchedAudio.insert(lane);
            }
        }
    if(positions.size()!=selectedAudio.size()+selectedClipIds.size()||!valid)return false;
    // All moves stay within the same kind of track; reject the entire group at a boundary.
    auto nextAudioSelection=selectedAudio;auto nextMidiSelection=selectedClipIds;
    if(vertical){
        nextAudioSelection.clear();
        for(int lane=0;lane<(int)before.audio.size();++lane){
            for(const auto& clip:before.audio[(size_t)lane])if(selectedAudio.count({lane,clip.id})){
                auto& from=audio[(size_t)lane];
                from.erase(std::remove_if(from.begin(),from.end(),[&](const auto& c){return c.id==clip.id;}),from.end());
                const int dest=lane+laneDelta;
                audio[(size_t)dest].push_back(clip);touchedAudio.insert(lane);touchedAudio.insert(dest);
                nextAudioSelection.insert({dest,clip.id});changed=true;
            }
        }
    }
    int candidateId=nextClipId;
    std::map<std::pair<juce::String,int>,PermanentClipGroup> copiedGroups;
    auto registerCopy=[&](const juce::String& oldKey,const juce::String& newKey,int repeat){
        const auto id=groupFor(oldKey);if(groupingSuspended||id.isEmpty())return;
        auto& group=copiedGroups[{id,repeat}];const auto& original=permanentGroups.at(id);
        group.name=(original.name+juce::String::fromUTF8(" — copie")).substring(0,80);group.colour=original.colour;group.parent=original.parent;group.macros=original.macros;for(auto& macro:group.macros){macro.midiChannel=0;macro.midiCC=-1;}group.members.insert(newKey);
    };
    if(copying){
        const double span=last-first;
        const double stride=grid>0?std::ceil(span/grid)*grid:span;
        if(!std::isfinite(stride)||stride<=0||positions.size()>4096)return false;
        nextAudioSelection.clear();nextMidiSelection.clear();
        auto copies=[&](auto& clips,const auto& originals){
            for(const auto& clip:originals)if(selectedClipIds.count(clip.id)){
                for(int n=1;n<=repeats;++n){
                    if(candidateId<=0||candidateId>=std::numeric_limits<int>::max()){valid=false;return;}
                    auto copy=LibertyMidiClipEditing::copyClipAt(clip,candidateId++,clip.trackLane,clip.startSeconds+n*stride);
                    if(!std::isfinite(copy.startSeconds+copy.lengthSeconds)){valid=false;return;}
                    registerCopy(midiGroupKey(clip.id),midiGroupKey(copy.id),n);
                    nextMidiSelection.insert(copy.id);clips.push_back(std::move(copy));changed=true;
                }
            }
        };
        copies(midi,before.midi);copies(instruments,before.instruments);
        for(int lane=0;lane<(int)before.audio.size();++lane)
            for(const auto& clip:before.audio[(size_t)lane])if(selectedAudio.count({lane,clip.id})){
                for(int n=1;n<=repeats;++n){
                    auto copy=clip;copy.id=juce::Uuid().toString();copy.startSeconds+=n*stride;
                    registerCopy(audioGroupKey(clip.id),audioGroupKey(copy.id),n);
                    nextAudioSelection.insert({lane,copy.id});audio[(size_t)lane].push_back(std::move(copy));
                    touchedAudio.insert(lane);changed=true;
                }
            }
        if(!valid)return false;
    }
    if(command>=0&&command<=3){
        if(!LibertyMidiClipEditing::groupPositions(positions,
            static_cast<LibertyMidiClipEditing::PositionOperation>(command),grid))return false;
        for(size_t i=0;i<starts.size();++i){
            changed=changed||*starts[i]!=positions[i].start;*starts[i]=positions[i].start;
        }
        for(const auto& key:selectedAudio)touchedAudio.insert(key.first);
    }
    // Preserve container ancestors only for a complete copied subtree.
    if(!copiedGroups.empty()){
        const auto keys=selectionKeys();
        std::map<juce::String,bool> complete;
        std::set<std::pair<juce::String,int>> containers;
        for(const auto& entry:copiedGroups){
            auto parent=entry.second.parent;
            while(parent.isNotEmpty()&&permanentGroups.count(parent)){
                const auto& g=permanentGroups.at(parent);
                if(g.container){
                    auto found=complete.find(parent);
                    if(found==complete.end()){
                        const auto members=hierarchicalMembers({parent});
                        found=complete.emplace(parent,!members.empty()&&std::includes(keys.begin(),keys.end(),members.begin(),members.end())).first;
                    }
                    if(found->second)containers.insert({parent,entry.first.second});
                }
                parent=g.parent;
            }
        }
        for(const auto& key:containers){
            auto group=permanentGroups.at(key.first);
            group.name=(group.name+juce::String::fromUTF8(" — copie")).substring(0,80);
            group.members.clear();group.locked=false;for(auto& macro:group.macros){macro.midiChannel=0;macro.midiCC=-1;}copiedGroups.emplace(key,std::move(group));
        }
    }
    if(permanentGroups.size()+copiedGroups.size()>4096)return false;
    if(!changed)return false;
    for(int lane:touchedAudio)for(const auto& clip:audio[(size_t)lane])
        if(!AudioEngine::validAudioClip(clip))return false;
    // One transaction, rollback the already-published lanes on failure.
    beginArrangementEdit();
    std::vector<int> published;
    for(int lane:touchedAudio){
        if(!owner.audioEngine.replaceArrangementAudioClips(lane,audio[(size_t)lane])){
            for(int previous:published)owner.audioEngine.replaceArrangementAudioClips(previous,before.audio[(size_t)previous]);
            for(int previous:published)refreshAudio(previous);
            finishArrangementEdit();return false;
        }
        published.push_back(lane);
    }
    const int formerActive=activeIndex;const bool formerInstrument=activeInstrument;
    activeIndex=-1;midiClips=std::move(midi);instrumentClips=std::move(instruments);
    if(formerActive>=0)selectClip(formerInstrument,formerActive);
    nextClipId=candidateId;selectedAudio=std::move(nextAudioSelection);selectedClipIds=std::move(nextMidiSelection);
    std::map<std::pair<juce::String,int>,juce::String> newGroupIds;
    for(const auto& entry:copiedGroups)if(entry.second.container||entry.second.members.size()>=2)newGroupIds[entry.first]=juce::Uuid().toString();
    for(auto& entry:copiedGroups){
        const auto fresh=newGroupIds.find(entry.first);if(fresh==newGroupIds.end())continue;
        const auto parent=newGroupIds.find({entry.second.parent,entry.first.second});
        entry.second.parent=parent==newGroupIds.end()?juce::String{}:parent->second;
        permanentGroups.emplace(fresh->second,std::move(entry.second));
    }
    rebuildGroupIndex();
    for(int lane:published)refreshAudio(lane);
    syncPlayback();finishArrangementEdit();
    operationMessage=juce::String::fromUTF8("Édition collective des clips appliquée");
    owner.repaint();repaint();return true;
}
bool toggleGroupClipSelection(juce::Point<int> p){
    if(inlineMidiMode||activeArrangeTool!=0)return false;
    const auto clicked=permanentKeyAt(p);const auto groupId=groupRoot(groupFor(clicked));
    if(!groupingSuspended&&groupId.isNotEmpty()){
        const auto members=hierarchicalMembers({groupId});
        if(selectionKeys().count(clicked)){
            for(auto it=selectedAudio.begin();it!=selectedAudio.end();)
                if(members.count(audioGroupKey(it->second)))it=selectedAudio.erase(it);else ++it;
            for(auto it=selectedClipIds.begin();it!=selectedClipIds.end();)
                if(members.count(midiGroupKey(*it)))it=selectedClipIds.erase(it);else ++it;
        }else{
            const int lane=audioLaneAt(p);
            if(lane>=0)selectedAudio.insert({lane,audioAt(p)});
            else {bool instrument=false;const int index=findClipAt(p,instrument);if(index>=0)selectedClipIds.insert((instrument?instrumentClips:midiClips)[(size_t)index].id);}
            expandPermanentSelection();
        }
        arrangementFocus=true;grabKeyboardFocus();repaint();return true;
    }
    const int track=audioLaneAt(p);
    if(track>=0){
        const auto id=audioAt(p);if(id.isEmpty())return false;
        const AudioKey key{track,id};
        if(selectedAudio.count(key))selectedAudio.erase(key);else selectedAudio.insert(key);
    }else{
        bool instrument=false;const int index=findClipAt(p,instrument);if(index<0)return false;
        const int id=(instrument?instrumentClips:midiClips)[(size_t)index].id;
        if(selectedClipIds.count(id))selectedClipIds.erase(id);else selectedClipIds.insert(id);
    }
    arrangementFocus=true;grabKeyboardFocus();
    operationMessage=juce::String((int)(selectedAudio.size()+selectedClipIds.size()))+juce::String::fromUTF8(" clips sélectionnés");
    repaint();return true;
}
juce::ThreadPool stretchRenderPool{1};
bool cancelAsyncStretch(){
    if(!asyncStretchCancel)return false;
    asyncStretchCancel->store(true,std::memory_order_release);
    operationMessage=juce::String::fromUTF8("Annulation du rendu demandée…");repaint();return true;
}
bool startAsyncStretch(double percent,int tonal=0){
    if(selectionLocked())return false;
    if(asyncStretchCancel||pendingEdit||selectedAudio.empty()||selectedAudio.size()>12||
       !std::isfinite(percent)||percent<25||percent>400||percent==100)return false;
    const auto before=captureArrangement();
    std::vector<std::pair<AudioKey,AudioClip>> jobs;
    double bytes=0;
    for(const auto& key:selectedAudio){
        if(key.first<0||key.first>=(int)before.audio.size())return false;
        const auto& lane=before.audio[(size_t)key.first];
        const auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& clip){return clip.id==key.second;});
        if(it==lane.end()||!AudioEngine::canRenderRawStretch(*it))return false;
        if(tonal==2&&(it->sourceBuffer->getNumChannels()!=1||it->lengthSeconds>20))return false;
        bytes+=it->lengthSeconds*percent/100*it->sourceSampleRate*2*sizeof(float);
        if(!std::isfinite(bytes)||bytes>128ull*1024*1024)return false;
        jobs.push_back({key,*it});
    }
    const auto cancel=std::make_shared<std::atomic<bool>>(false);asyncStretchCancel=cancel;
    const auto signature=before.signature;const auto selection=selectedAudio;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    operationMessage=juce::String::fromUTF8("Rendu Time Stretch : 0/")+juce::String((int)jobs.size())+
        juce::String::fromUTF8(" — Échap pour annuler");repaint();
    stretchRenderPool.addJob([safe,cancel,signature,selection,jobs=std::move(jobs),percent,tonal]() mutable{
        bool ok=true;int done=0;const int total=(int)jobs.size();
        for(auto& job:jobs){
            if(cancel->load(std::memory_order_acquire)){ok=false;break;}
            AudioClip rendered;
            const double seconds=job.second.lengthSeconds*percent/100;
            const bool renderedOk=tonal==2?AudioEngine::prepareMelodicArrangementClip(job.second,seconds,rendered,cancel.get())
                :tonal==1?AudioEngine::prepareTonalArrangementClip(job.second,seconds,rendered,cancel.get())
                :AudioEngine::prepareRawStretchedArrangementClip(job.second,seconds,rendered);
            if(!renderedOk){ok=false;break;}
            job.second=std::move(rendered);++done;
            juce::MessageManager::callAsync([safe,cancel,done,total]{
                if(!safe||safe->asyncStretchCancel!=cancel||cancel->load())return;
                safe->operationMessage=juce::String::fromUTF8("Rendu Time Stretch : ")+juce::String(done)+"/"+juce::String(total)+
                    juce::String::fromUTF8(" — Échap pour annuler");safe->repaint();
            });
        }
        juce::MessageManager::callAsync([safe,cancel,signature,selection,jobs=std::move(jobs),ok]() mutable{
            if(!safe||safe->asyncStretchCancel!=cancel)return;
            safe->asyncStretchCancel.reset();
            if(!ok||cancel->load()||safe->pendingEdit||safe->selectedAudio!=selection||
               safe->captureArrangement().signature!=signature){
                safe->operationMessage=juce::String::fromUTF8("Rendu annulé ou arrangement modifié — clips conservés");safe->repaint();return;
            }
            const auto previous=safe->captureArrangement();auto audio=previous.audio;std::set<int> lanes;
            for(auto& job:jobs){
                auto& lane=audio[(size_t)job.first.first];
                auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& clip){return clip.id==job.first.second;});
                if(it==lane.end())return;
                *it=std::move(job.second);lanes.insert(job.first.first);
            }
            safe->beginArrangementEdit();std::vector<int> published;bool applied=true;
            for(int lane:lanes){
                if(!safe->owner.audioEngine.replaceArrangementAudioClips(lane,audio[(size_t)lane])){applied=false;break;}
                published.push_back(lane);
            }
            if(!applied)for(int lane:published)safe->owner.audioEngine.replaceArrangementAudioClips(lane,previous.audio[(size_t)lane]);
            for(int lane:published)safe->refreshAudio(lane);
            safe->syncPlayback();safe->finishArrangementEdit();
            safe->operationMessage=juce::String::fromUTF8(applied?"Rendu Time Stretch terminé":"Rendu non appliqué — clips conservés");
            safe->owner.repaint();safe->repaint();
        });
    });
    return true;
}
bool splitSelectedAudioAt(double seconds){
    if(selectionLocked())return false;
    if(pendingEdit||selectedAudio.empty()||!std::isfinite(seconds)||seconds<0.)return false;
    const auto before=captureArrangement();auto audio=before.audio;
    auto selection=selectedAudio;std::set<int> lanes;
    for(int lane=0;lane<(int)audio.size();++lane){
        auto& clips=audio[(size_t)lane];
        for(size_t i=0;i<clips.size();++i){
            auto& left=clips[i];
            if(!selectedAudio.count({lane,left.id}))continue;
            const double cut=seconds-left.startSeconds;
            if(cut<=1.e-6||cut>=left.lengthSeconds-1.e-6)continue;
            auto right=left;right.id=juce::Uuid().toString();right.startSeconds=seconds;
            if(left.envelopeLengthSeconds<=0)left.envelopeLengthSeconds=left.offsetSeconds+left.lengthSeconds;
            right.envelopeLengthSeconds=left.envelopeLengthSeconds;
            const double phase=cut/left.lengthSeconds;
            if(!AudioEngine::cropClipAutomation(left.gainAutomation,0.,phase)||!AudioEngine::cropClipAutomation(left.panAutomation,0.,phase)||
               !AudioEngine::cropClipAutomation(right.gainAutomation,phase,1.)||!AudioEngine::cropClipAutomation(right.panAutomation,phase,1.))return false;
            right.offsetSeconds+=cut;right.lengthSeconds-=cut;left.lengthSeconds=cut;
            if(!AudioEngine::validAudioClip(left)||!AudioEngine::validAudioClip(right))return false;
            selection.insert({lane,right.id});
            clips.insert(clips.begin()+(int)i+1,std::move(right));++i;lanes.insert(lane);
        }
    }
    if(lanes.empty())return false;
    beginArrangementEdit();std::vector<int> published;
    for(int lane:lanes){
        if(!owner.audioEngine.replaceArrangementAudioClips(lane,audio[(size_t)lane])){
            for(int previous:published){owner.audioEngine.replaceArrangementAudioClips(previous,before.audio[(size_t)previous]);refreshAudio(previous);}
            finishArrangementEdit();return false;
        }
        published.push_back(lane);
    }
    selectedAudio=std::move(selection);
    for(int lane:published)refreshAudio(lane);
    finishArrangementEdit();operationMessage=juce::String::fromUTF8("Découpage collectif appliqué");repaint();return true;
}
void selectAudioOnSelectedTracks(){
    std::set<int> lanes;for(const auto& key:selectedAudio)lanes.insert(key.first);
    for(int lane:lanes)for(const auto& clip:owner.audioEngine.getArrangementAudioClips(lane))
        selectedAudio.insert({lane,clip.id});
    operationMessage=juce::String((int)selectedAudio.size())+juce::String::fromUTF8(" clips audio sélectionnés");repaint();
}
void showCollectiveInspector(){
    int count=0,muted=0,reversed=0;double total=0.,minGain=1.e30,maxGain=0.;
    std::set<int> lanes;
    for(const auto& key:selectedAudio)lanes.insert(key.first);
    for(int lane:lanes)for(const auto& c:owner.audioEngine.getArrangementAudioClips(lane))
        if(selectedAudio.count({lane,c.id})){
            ++count;muted+=c.muted?1:0;reversed+=c.reverse?1:0;total+=c.lengthSeconds;
            minGain=std::min(minGain,(double)c.clipGain);maxGain=std::max(maxGain,(double)c.clipGain);
        }
    if(count==0)return;
    const auto db=[](double gain){return juce::String(20.*std::log10(std::max(1.e-9,gain)),1)+" dB";};
    juce::String summary=juce::String(count)+juce::String::fromUTF8(" clips audio — ")+juce::String((int)lanes.size())+juce::String::fromUTF8(" pistes\n");
    summary+=juce::String::fromUTF8("Durée cumulée : ")+juce::String(total,3)+" s\n";
    summary+=juce::String::fromUTF8("Gain min. / max. : ")+db(minGain)+" / "+db(maxGain)+"\n";
    summary+=juce::String::fromUTF8("Muets : ")+juce::String(muted)+juce::String::fromUTF8(" — Inversés : ")+juce::String(reversed);
    auto* dialog=new juce::AlertWindow(juce::String::fromUTF8("INSPECTEUR COLLECTIF"),summary,juce::MessageBoxIconType::NoIcon);
    dialog->addButton("Gain",1);dialog->addButton("Fondus",2);dialog->addButton("Fermer",0,juce::KeyPress(juce::KeyPress::escapeKey));
    const auto selection=selectedAudio;const auto midiSelection=selectedClipIds;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,selection,midiSelection](int result){
        std::unique_ptr<juce::AlertWindow> owned(dialog);
        if(!safe||safe->selectedAudio!=selection||safe->selectedClipIds!=midiSelection)return;
        if(result==1||result==2)juce::MessageManager::callAsync([safe,result,selection,midiSelection]{
            if(safe&&safe->selectedAudio==selection&&safe->selectedClipIds==midiSelection)
                safe->showPrecisionValueDialog(result==1?24:27);
        });
    }),false);
}
juce::ThreadPool smartAnalysisPool{1};
bool cancelSmartAnalysis(){
    if(!smartAnalysisCancel)return false;
    smartAnalysisCancel->store(true);
    operationMessage=juce::String::fromUTF8("Annulation de l’analyse demandée…");repaint();return true;
}
struct SmartSourceJob{
    AudioKey key;AudioClip clip;int start=0,end=0,channels=0;
    double peak=0.,rms=0.,integrated=LibertyMastering::unavailable,tp=LibertyMastering::unavailable;
};
bool startSmartAudioAnalysis(int mode,double target=-23.){
    if(mode!=0&&selectionLocked())return false;
    if(smartAnalysisCancel||pendingEdit||selectedAudio.empty()||selectedAudio.size()>1000||
       (mode!=0&&mode!=35&&mode!=36)||!std::isfinite(target)||target<-36.||target>0.)return false;
    const auto before=captureArrangement();const auto selection=selectedAudio;
    std::vector<SmartSourceJob> jobs;std::uint64_t total=0;
    for(const auto& key:selection){
        if(key.first<0||key.first>=(int)before.audio.size())return false;
        const auto& lane=before.audio[(size_t)key.first];
        const auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& c){return c.id==key.second;});
        if(it==lane.end())return false;
        const auto& c=*it;
        if(!AudioEngine::validAudioClip(c)||!c.sourceBuffer||c.warp.enabled||c.pitchSemitones!=0.||
           c.sourceSampleRate<8000.||c.sourceSampleRate>384000.||c.sourceBuffer->getNumChannels()<1||
           c.sourceBuffer->getNumChannels()>2||c.muted)return false;
        const int n=c.sourceBuffer->getNumSamples();
        const double lo=c.trimStartFraction*n,hi=c.trimEndFraction*n;
        const double a=c.offsetSeconds*c.sourceSampleRate,b=(c.offsetSeconds+c.lengthSeconds)*c.sourceSampleRate;
        if(!std::isfinite(a)||!std::isfinite(b)||a<0.||a>=hi-lo)return false;
        const double low=c.reverse?hi-std::min(b,hi-lo):lo+a;
        const double high=c.reverse?hi-a:lo+std::min(b,hi-lo);
        const int start=juce::jlimit(0,n,(int)std::floor(low));
        const int end=juce::jlimit(start,n,(int)std::ceil(high));
        if(end<=start)return false;
        total+=(std::uint64_t)(end-start);
        if(total>8000000ull)return false;
        jobs.push_back({key,c,start,end,c.sourceBuffer->getNumChannels()});
    }
    const auto cancel=std::make_shared<std::atomic<bool>>(false);smartAnalysisCancel=cancel;
    const auto signature=before.signature;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    operationMessage=juce::String::fromUTF8("Analyse audio : 0 % — Échap pour annuler");repaint();
    smartAnalysisPool.addJob([safe,cancel,signature,selection,jobs=std::move(jobs),total,mode,target]() mutable{
        bool ok=true;std::uint64_t processed=0;int progress=-1;
        try{
            auto meter=std::make_unique<LibertyMastering::Meter>();
            std::array<LibertyImmersive::Frame,1024> frames{};
            for(auto& job:jobs){
                if(cancel->load()){ok=false;break;}
                meter->configure(job.clip.sourceSampleRate);
                double energy=0.;
                for(int offset=0;offset<job.end-job.start&&!cancel->load();offset+=1024){
                    const int count=std::min(1024,job.end-job.start-offset);
                    for(int i=0;i<count;++i){
                        const int j=job.clip.reverse?job.end-1-offset-i:job.start+offset+i;
                        const float l=job.clip.sourceBuffer->getSample(0,j);
                        const float r=job.channels==2?job.clip.sourceBuffer->getSample(1,j):0.f;
                        if(!std::isfinite(l)||!std::isfinite(r)){ok=false;break;}
                        frames[(size_t)i]={l,r};
                        energy+=(double)l*l+(double)r*r;
                        job.peak=std::max({job.peak,std::abs((double)l),std::abs((double)r)});
                    }
                    if(!ok)break;
                    meter->push(frames.data(),(size_t)count);processed+=count;
                    const int p=(int)(processed*100/total);
                    if(p/5!=progress/5){progress=p;
                        juce::MessageManager::callAsync([safe,cancel,p]{
                            if(!safe||safe->stopped.load()||safe->smartAnalysisCancel!=cancel||cancel->load())return;
                            safe->operationMessage=juce::String::fromUTF8("Analyse audio : ")+juce::String(p)+juce::String::fromUTF8(" % — Échap pour annuler");safe->repaint();
                        });
                    }
                }
                if(!ok||cancel->load()){ok=false;break;}
                meter->finish();const auto reading=meter->get();
                job.integrated=reading.integrated;job.tp=reading.truePeak;
                job.rms=std::sqrt(energy/(double(job.end-job.start)*job.channels));
            }
        }catch(...){ok=false;}
        juce::MessageManager::callAsync([safe,cancel,signature,selection,jobs=std::move(jobs),mode,target,ok]() mutable{
            if(!safe||safe->stopped.load()||safe->smartAnalysisCancel!=cancel)return;
            safe->smartAnalysisCancel.reset();
            if(!ok||cancel->load()||safe->pendingEdit||safe->selectedAudio!=selection||
               safe->captureArrangement().signature!=signature){
                safe->operationMessage=juce::String::fromUTF8("Analyse annulée ou arrangement modifié — clips conservés");safe->repaint();return;
            }
            auto number=[](double n){return std::isfinite(n)?juce::String(n,1):juce::String("--");};
            if(mode==0){
                juce::String report=juce::String::fromUTF8("Sources à gain unitaire, avant fondus et mixage. True Peak estimé 8x.\n");
                int shown=0;
                for(const auto& j:jobs){
                    if(shown++>=12)break;
                    report+=j.clip.sourceName+" | P "+number(LibertyMastering::amplitudeDb(j.peak))+" | RMS "+number(LibertyMastering::amplitudeDb(j.rms))+
                        " dBFS | "+number(j.integrated)+" LUFS | "+number(j.tp)+" dBTP\n";
                }
                if(jobs.size()>12)report+=juce::String::fromUTF8("Affichage limité aux 12 premiers clips.");
                safe->operationMessage.clear();safe->repaint();
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,juce::String::fromUTF8("Analyse audio collective"),report);return;
            }
            const auto previous=safe->captureArrangement();auto audio=previous.audio;std::set<int> lanes;
            const double maxGainDb=20.*std::log10(4.);
            double commonLufs=LibertyMastering::unavailable,commonTp=LibertyMastering::unavailable,commonMax=maxGainDb;
            bool valid=true;
            for(const auto& j:jobs){
                if(!std::isfinite(j.integrated)||!std::isfinite(j.tp)||(mode==36&&j.clip.clipGain<=0.)){valid=false;break;}
                const double oldDb=LibertyMastering::amplitudeDb(j.clip.clipGain);
                commonLufs=std::max(commonLufs,j.integrated+oldDb);commonTp=std::max(commonTp,j.tp+oldDb);
                commonMax=std::min(commonMax,maxGainDb-oldDb);
            }
            const double relative=LibertyMastering::boundedLoudnessGainDb(commonLufs,commonTp,target,commonMax);
            if(mode==36&&!std::isfinite(relative))valid=false;
            if(valid)for(const auto& j:jobs){
                auto& lane=audio[(size_t)j.key.first];
                auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& c){return c.id==j.key.second;});
                if(it==lane.end()){valid=false;break;}
                const double db=mode==35?LibertyMastering::boundedLoudnessGainDb(j.integrated,j.tp,target,maxGainDb):LibertyMastering::amplitudeDb(j.clip.clipGain)+relative;
                if(!std::isfinite(db)){valid=false;break;}
                it->clipGain=(float)std::min(4.,std::pow(10.,db/20.));
                if(!AudioEngine::validAudioClip(*it)){valid=false;break;}
                lanes.insert(j.key.first);
            }
            if(!valid){safe->operationMessage=juce::String::fromUTF8("Sonie indisponible ou clip silencieux — clips conservés");safe->repaint();return;}
            safe->beginArrangementEdit();std::vector<int> published;
            for(int lane:lanes){
                if(!safe->owner.audioEngine.replaceArrangementAudioClips(lane,audio[(size_t)lane])){valid=false;break;}
                published.push_back(lane);
            }
            if(!valid)for(int lane:published)safe->owner.audioEngine.replaceArrangementAudioClips(lane,previous.audio[(size_t)lane]);
            for(int lane:published)safe->refreshAudio(lane);
            safe->finishArrangementEdit();safe->operationMessage=juce::String::fromUTF8(valid?"Normalisation LUFS source appliquée — plafond estimé -1 dBTP":"Normalisation non appliquée — clips conservés");safe->repaint();
        });
    });
    return true;
}
struct SilenceJob {
    AudioKey key;AudioClip clip;int count=0,sourceStart=0;
    std::vector<LibertySmartSilence::Range> cuts;
    std::array<float,2048> waveform{};
    double threshold=-55.;
};
bool applySilencePlan(const std::vector<SilenceJob>& jobs,const juce::String& signature,
                      const std::set<AudioKey>& selection,double fadeMs){
    if(pendingEdit||selectedAudio!=selection||captureArrangement().signature!=signature||
       !std::isfinite(fadeMs)||fadeMs<0.||fadeMs>50.)return false;
    const auto before=captureArrangement();auto audio=before.audio;auto nextSelection=selection;
    std::set<int> lanes;
    for(const auto& job:jobs){
        if(job.cuts.empty())continue;
        if(job.key.first<0||job.key.first>=(int)audio.size()||!selection.count(job.key)||
           job.count<1||job.sourceStart<0)return false;
        int last=0;
        for(const auto& cut:job.cuts){
            if(cut.start<last||cut.end<=cut.start||cut.end>job.count)return false;
            last=cut.end;
        }
        auto& lane=audio[(size_t)job.key.first];
        const auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& c){return c.id==job.key.second;});
        if(it==lane.end())return false;
        const auto index=(size_t)std::distance(lane.begin(),it);
        const auto original=*it;const double rate=original.sourceSampleRate;
        if(!original.sourceBuffer||rate<=0.||job.sourceStart>original.sourceBuffer->getNumSamples()-job.count)return false;
        const double n=original.sourceBuffer->getNumSamples();
        for(const auto& cut:job.cuts)
            if(cut.start/rate<original.fadeInSeconds||cut.end/rate>original.lengthSeconds-original.fadeOutSeconds+1.e-8)return false;
        std::vector<AudioClip> pieces;
        for(const auto& range:LibertySmartSilence::retained(job.count,job.cuts)){
            auto piece=original;
            if(!pieces.empty())piece.id=juce::Uuid().toString();
            piece.startSeconds=original.startSeconds+range.start/rate;
            piece.lengthSeconds=std::min(original.lengthSeconds,range.end/rate)-range.start/rate;
            piece.trimStartFraction=(job.sourceStart+range.start)/n;piece.trimEndFraction=(job.sourceStart+range.end)/n;
            piece.offsetSeconds=piece.envelopeLengthSeconds=0.;
            if(!AudioEngine::cropClipAutomation(piece.gainAutomation,range.start/rate/original.lengthSeconds,(range.start/rate+piece.lengthSeconds)/original.lengthSeconds)||
               !AudioEngine::cropClipAutomation(piece.panAutomation,range.start/rate/original.lengthSeconds,(range.start/rate+piece.lengthSeconds)/original.lengthSeconds))return false;
            const double fade=std::min(fadeMs*.001,piece.lengthSeconds*.5);
            piece.fadeInSeconds=range.start>0?fade:original.fadeInSeconds;
            piece.fadeOutSeconds=range.end<job.count?fade:original.fadeOutSeconds;
            piece.fadeInCurve=range.start>0?2:original.fadeInCurve;
            piece.fadeOutCurve=range.end<job.count?2:original.fadeOutCurve;
            if(!AudioEngine::validAudioClip(piece))return false;
            nextSelection.insert({job.key.first,piece.id});pieces.push_back(std::move(piece));
        }
        if(pieces.empty()||lane.size()-1+pieces.size()>4096)return false;
        lane.erase(lane.begin()+(int)index);
        lane.insert(lane.begin()+(int)index,pieces.begin(),pieces.end());lanes.insert(job.key.first);
    }
    if(lanes.empty())return false;
    beginArrangementEdit();std::vector<int> published;bool ok=true;
    for(int lane:lanes){
        if(!owner.audioEngine.replaceArrangementAudioClips(lane,audio[(size_t)lane])){ok=false;break;}
        published.push_back(lane);
    }
    if(!ok)for(int lane:published)owner.audioEngine.replaceArrangementAudioClips(lane,before.audio[(size_t)lane]);
    else selectedAudio=std::move(nextSelection);
    for(int lane:published)refreshAudio(lane);
    finishArrangementEdit();return ok;
}
class SilencePreviewPanel final:public juce::Component,private juce::Timer {
    std::vector<SilenceJob> jobs;
    std::vector<std::vector<bool>> enabled;
    std::vector<std::vector<LibertySmartSilence::Range>> originalCuts;
    int dragCut=-1,dragEdge=0,dragClip=-1;
    std::function<bool(const std::vector<SilenceJob>&)> apply;
    std::function<AudioEngine*()> engine;
    double fadeMs=5.;
    juce::TextButton confirm{"APPLIQUER"},cancel{"ANNULER"},playA{"A"},playB{"B"},stop{"STOP"};
    juce::ComboBox clipChoice;
    juce::Slider zoom,position;
    juce::Label status,info;
    juce::AudioSourcePlayer player;
    std::unique_ptr<juce::MemoryAudioSource> source;
    bool attached=false;double deadline=0.,previewRate=0.;
    int selected()const{return std::clamp(clipChoice.getSelectedId()-1,0,(int)jobs.size()-1);}
    double span()const{return 1./zoom.getValue();}
    double start()const{return position.getValue()*(1.-span());}
    juce::Rectangle<int> graph()const{return {16,102,588,184};}
    void refresh(){
        int count=0;double seconds=0.;
        for(size_t j=0;j<jobs.size();++j)for(size_t k=0;k<jobs[j].cuts.size();++k)if(enabled[j][k]){
            const auto& c=jobs[j].cuts[k];++count;seconds+=(c.end-c.start)/jobs[j].clip.sourceSampleRate;
        }
        status.setText(juce::String(count)+juce::String::fromUTF8(" zones à retirer — ")+juce::String(seconds,2)+" s",juce::dontSendNotification);
        confirm.setEnabled(count>0);repaint();
    }
    void stopAudio(){
        stopTimer();
        if(attached){if(auto* e=engine())e->getDeviceManager().removeAudioCallback(&player);attached=false;}
        player.setSource(nullptr);source.reset();
    }
    void timerCallback()override{
        auto* e=engine();auto* d=e?e->getDeviceManager().getCurrentAudioDevice():nullptr;
        if(!e||!d||e->isPlaying()||d->getCurrentSampleRate()!=previewRate||juce::Time::getMillisecondCounterHiRes()>=deadline)stopAudio();
    }
    void audition(bool edited){
        stopAudio();auto* e=engine();auto* d=e?e->getDeviceManager().getCurrentAudioDevice():nullptr;
        if(!d||e->isPlaying()){info.setText(juce::String::fromUTF8("Arrêtez le transport pour écouter."),juce::dontSendNotification);return;}
        const auto j=(size_t)selected();const auto& job=jobs[j];const double rate=d->getCurrentSampleRate(),sr=job.clip.sourceSampleRate;
        if(rate<8000.||rate>192000.)return;
        try{
            const double first=start()*job.count;
            const double last=std::min({double(job.count),(start()+span())*job.count,first+12.*sr});
            const int frames=(int)std::floor((last-first)*rate/sr);
            if(frames<2)return;
            std::vector<LibertySmartSilence::Range> cuts;
            for(size_t k=0;k<job.cuts.size();++k)if(enabled[j][k])cuts.push_back(job.cuts[k]);
            const auto keep=LibertySmartSilence::retained(job.count,cuts);
            juce::AudioBuffer<float> buffer(2,frames);buffer.clear();size_t region=0;
            // Common, conservative gain for both variants, without per-variant normalization.
            const float gain=std::min(job.clip.clipGain,.95f/std::max(.000001f,*std::max_element(job.waveform.begin(),job.waveform.end())));
            for(int i=0;i<frames;++i){
                const double x=first+i*sr/rate;
                while(region<keep.size()&&x>=keep[region].end)++region;
                double envelope=1.;
                const double t=x/sr;
                if(job.clip.fadeInSeconds>0.)envelope=std::min(envelope,LibertyAudioCrossfade::manualFadeLevel(job.clip.fadeInCurve,t/job.clip.fadeInSeconds,true));
                if(job.clip.fadeOutSeconds>0.)envelope=std::min(envelope,LibertyAudioCrossfade::manualFadeLevel(job.clip.fadeOutCurve,(t-(job.clip.lengthSeconds-job.clip.fadeOutSeconds))/job.clip.fadeOutSeconds,false));
                if(edited){
                    if(region>=keep.size()||x<keep[region].start)continue;
                    const auto& k=keep[region];const double f=std::min(fadeMs*.001*sr,(k.end-k.start)*.5);
                    if(f>0.&&k.start>0)envelope=std::min(envelope,LibertyAudioCrossfade::manualFadeLevel(2,(x-k.start)/f,true));
                    if(f>0.&&k.end<job.count)envelope=std::min(envelope,LibertyAudioCrossfade::manualFadeLevel(2,(x-(k.end-f))/f,false));
                }
                const int i0=std::clamp((int)std::floor(x),0,job.count-1);
                const int i1=std::min(i0+1,job.count-1);
                for(int ch=0;ch<2;++ch){
                    const int c=std::min(ch,job.clip.sourceBuffer->getNumChannels()-1);
                    const float a=job.clip.sourceBuffer->getSample(c,job.sourceStart+i0),b=job.clip.sourceBuffer->getSample(c,job.sourceStart+i1);
                    buffer.setSample(ch,i,(float)((a+(b-a)*(x-i0))*gain*envelope));
                }
            }
            const int ramp=std::min(frames/2,(int)(rate*.005));
            if(ramp>0){buffer.applyGainRamp(0,ramp,0.f,1.f);buffer.applyGainRamp(frames-ramp,ramp,1.f,0.f);}
            source=std::make_unique<juce::MemoryAudioSource>(buffer,true);player.setSource(source.get());
            e->getDeviceManager().addAudioCallback(&player);attached=true;previewRate=rate;deadline=juce::Time::getMillisecondCounterHiRes()+1000.*frames/rate;startTimer(30);
            info.setText(juce::String::fromUTF8(edited?"B : silences sélectionnés retirés":"A : source originale")+juce::String::fromUTF8(" — 12 s max."),juce::dontSendNotification);
        }catch(...){stopAudio();info.setText(juce::String::fromUTF8("Préécoute indisponible."),juce::dontSendNotification);}
    }
public:
    SilencePreviewPanel(std::vector<SilenceJob> j,std::function<bool(const std::vector<SilenceJob>&)> a,std::function<AudioEngine*()> e,double f)
        :jobs(std::move(j)),apply(std::move(a)),engine(std::move(e)),fadeMs(f){
        setSize(620,420);
        for(auto* c:std::initializer_list<juce::Component*>{&confirm,&cancel,&playA,&playB,&stop,&clipChoice,&zoom,&position,&status,&info})addAndMakeVisible(c);
        for(size_t i=0;i<jobs.size();++i){enabled.emplace_back(jobs[i].cuts.size(),true);originalCuts.push_back(jobs[i].cuts);clipChoice.addItem(juce::String((int)i+1)+" | "+jobs[i].clip.sourceName,(int)i+1);}
        clipChoice.setSelectedId(1,juce::dontSendNotification);
        zoom.setRange(1.,16.,1.);zoom.setValue(1.);zoom.setTextBoxStyle(juce::Slider::TextBoxRight,false,48,24);
        position.setRange(0.,1.,.001);position.setValue(0.);position.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        clipChoice.onChange=[this]{stopAudio();repaint();};
        zoom.onValueChange=[this]{stopAudio();repaint();};position.onValueChange=[this]{stopAudio();repaint();};
        playA.onClick=[this]{audition(false);};playB.onClick=[this]{audition(true);};stop.onClick=[this]{stopAudio();};
        confirm.onClick=[this]{
            stopAudio();auto plan=jobs;
            for(size_t i=0;i<plan.size();++i){plan[i].cuts.clear();for(size_t k=0;k<jobs[i].cuts.size();++k)if(enabled[i][k])plan[i].cuts.push_back(jobs[i].cuts[k]);}
            if(apply&&apply(plan))close();else status.setText(juce::String::fromUTF8("Arrangement modifié ou opération impossible"),juce::dontSendNotification);
        };
        cancel.onClick=[this]{close();};refresh();
    }
    ~SilencePreviewPanel()override{stopAudio();}
    bool controlsWithinBoundsForTest()const{
        std::vector<juce::Rectangle<int>> boxes;
        for(int i=0;i<getNumChildComponents();++i){
            const auto* child=getChildComponent(i);
            const auto b=child->getBounds();
            if(b.isEmpty()||!getLocalBounds().contains(b)||graph().intersects(b))return false;
            for(const auto& previous:boxes)if(previous.intersects(b))return false;
            boxes.push_back(b);
        }
        return getLocalBounds().contains(graph())&&getWidth()<=1280&&getHeight()<=720;
    }
    void close(){stopAudio();if(auto* w=findParentComponentOfClass<juce::DialogWindow>())w->exitModalState(0);}
    void resized()override{
        clipChoice.setBounds(16,36,588,26);zoom.setBounds(64,68,220,26);position.setBounds(350,68,254,26);
        info.setBounds(16,290,588,24);status.setBounds(16,320,588,24);
        playA.setBounds(16,378,55,28);playB.setBounds(78,378,55,28);stop.setBounds(140,378,72,28);
        cancel.setBounds(342,378,120,28);confirm.setBounds(480,378,124,28);
    }
    void mouseDown(const juce::MouseEvent& e)override{
        const auto g=graph();if(!g.contains(e.getPosition()))return;
        const size_t j=(size_t)selected();const double x=(start()+span()*(e.position.x-g.getX())/g.getWidth())*jobs[j].count;
        if(e.mods.isShiftDown()){
            const double tolerance=7.*span()*jobs[j].count/g.getWidth();
            double best=tolerance;dragCut=-1;
            for(size_t k=0;k<jobs[j].cuts.size();++k){
                const auto& c=jobs[j].cuts[k];
                if(std::abs(x-c.start)<=best){best=std::abs(x-c.start);dragCut=(int)k;dragEdge=1;}
                if(std::abs(x-c.end)<=best){best=std::abs(x-c.end);dragCut=(int)k;dragEdge=2;}
            }
            if(dragCut>=0){dragClip=(int)j;stopAudio();}return;
        }
        for(size_t k=0;k<jobs[j].cuts.size();++k){const auto& cut=jobs[j].cuts[k];if(x>=cut.start&&x<cut.end){stopAudio();enabled[j][k]=!enabled[j][k];refresh();return;}}
    }
    void mouseDrag(const juce::MouseEvent& e)override{
        if(dragCut<0||dragClip!=selected())return;
        auto& job=jobs[(size_t)dragClip];auto& cut=job.cuts[(size_t)dragCut];
        const auto bounds=originalCuts[(size_t)dragClip][(size_t)dragCut];
        const auto g=graph();
        const int x=(int)std::llround(std::clamp(start()+span()*(e.position.x-g.getX())/g.getWidth(),0.,1.)*job.count);
        const int minimum=std::min(bounds.end-bounds.start,(int)std::ceil(job.clip.sourceSampleRate*.02));
        const int minKeep=(int)std::ceil(job.clip.sourceSampleRate*.01);
        if(dragEdge==1){
            int v=std::clamp(x,bounds.start,cut.end-minimum);
            if(bounds.start==0&&v>0&&v<minKeep)v=0;
            cut.start=v;
        }else{
            int v=std::clamp(x,cut.start+minimum,bounds.end);
            if(bounds.end==job.count&&v<job.count&&job.count-v<minKeep)v=job.count;
            cut.end=v;
        }
        refresh();
    }
    void mouseUp(const juce::MouseEvent&)override{dragCut=-1;dragClip=-1;}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101c2b));g.setColour(juce::Colour(0xffd5edff));g.setFont(13.f);
        g.drawText(juce::String::fromUTF8("Clic : retirer / conserver | Maj + glisser : ajuster une limite"),16,8,588,24,juce::Justification::centredLeft);
        g.drawText("Zoom",16,68,48,26,juce::Justification::centredLeft);
        g.drawText("Position",288,68,60,26,juce::Justification::centredLeft);
        if(jobs.empty())return;
        const size_t j=(size_t)selected();const auto& job=jobs[j];const auto box=graph();
        g.setColour(juce::Colour(0xff1b3042));g.fillRect(box);
        const auto xFor=[&](double sample){return box.getX()+box.getWidth()*(sample/job.count-start())/span();};
        {
            juce::Graphics::ScopedSaveState clip(g);g.reduceClipRegion(box);
            for(size_t k=0;k<job.cuts.size();++k){
                const auto& c=job.cuts[k];const float x=(float)xFor(c.start),w=(float)(xFor(c.end)-x);
                g.setColour(juce::Colour(enabled[j][k]?0xff934d49:0xff536271));g.fillRect(x,(float)box.getY(),std::max(1.f,w),(float)box.getHeight());
            }
            g.setColour(juce::Colour(0xffb9e1f6));
            for(int x=0;x<box.getWidth();++x){
                const int a=std::clamp((int)std::floor((start()+span()*x/box.getWidth())*job.waveform.size()),0,(int)job.waveform.size()-1);
                const int b=std::clamp((int)std::ceil((start()+span()*(x+1)/box.getWidth())*job.waveform.size()),a+1,(int)job.waveform.size());
                float peak=0.f;for(int i=a;i<b;++i)peak=std::max(peak,job.waveform[(size_t)i]);
                const float h=std::min(1.f,peak)*box.getHeight()*.48f;
                g.drawVerticalLine(box.getX()+x,box.getCentreY()-h,box.getCentreY()+h);
            }
        }
        g.setColour(juce::Colour(0xffabc6da));g.drawText(juce::String::fromUTF8("Seuil utilisé : ")+juce::String(job.threshold,1)+" dBFS | "+juce::String(start()*job.clip.lengthSeconds,2)+" - "+juce::String((start()+span())*job.clip.lengthSeconds,2)+" s",16,348,588,20,juce::Justification::centredLeft);
    }
};
juce::Component::SafePointer<SilencePreviewPanel> silencePreview;
void closeSilencePreview(){if(silencePreview)silencePreview->close();}
bool startSilenceAnalysis(LibertySmartSilence::Settings settings,double fadeMs,bool automatic=false){
    if(selectionLocked())return false;
    if(silencePreview||smartAnalysisCancel||pendingEdit||selectedAudio.empty()||selectedAudio.size()>1000||
       !std::isfinite(fadeMs)||fadeMs<0.||fadeMs>50.)return false;
    const auto before=captureArrangement();const auto selection=selectedAudio;
    std::vector<SilenceJob> jobs;std::uint64_t total=0;
    for(const auto& key:selection){
        if(key.first<0||key.first>=(int)before.audio.size())return false;
        const auto& lane=before.audio[(size_t)key.first];
        const auto it=std::find_if(lane.begin(),lane.end(),[&](const auto& c){return c.id==key.second;});
        if(it==lane.end())return false;
        const auto& c=*it;
        // Ordinary full-clip fades are preserved; reject inherited split envelopes.
        if(!AudioEngine::validAudioClip(c)||!c.sourceBuffer||c.warp.enabled||c.reverse||c.muted||
           c.pitchSemitones!=0.||
           ((c.fadeInSeconds>0.||c.fadeOutSeconds>0.)&&(c.offsetSeconds!=0.||
            (c.envelopeLengthSeconds>0.&&std::abs(c.envelopeLengthSeconds-c.lengthSeconds)>1.e-8)))||
           c.sourceSampleRate<8000.||c.sourceSampleRate>384000.||
           c.sourceBuffer->getNumChannels()>2)return false;
        for(const auto& other:lane)if(other.id!=c.id&&other.startSeconds<c.startSeconds+c.lengthSeconds&&
            c.startSeconds<other.startSeconds+other.lengthSeconds)return false;
        const double frames=c.lengthSeconds*c.sourceSampleRate,n=c.sourceBuffer->getNumSamples();
        const double first=c.trimStartFraction*n+c.offsetSeconds*c.sourceSampleRate;
        const double end=c.trimEndFraction*n;
        if(!std::isfinite(frames)||!std::isfinite(first)||frames<1.||first<0.||first+frames>end+1.e-6||
           std::abs(frames-std::round(frames))>1.e-5||std::abs(first-std::round(first))>1.e-5)return false;
        const int count=(int)std::llround(frames),sourceStart=(int)std::llround(first);
        total+=(std::uint64_t)count;if(total>32000000ull)return false;
        SilenceJob job;job.key=key;job.clip=c;job.count=count;job.sourceStart=sourceStart;jobs.push_back(std::move(job));
    }
    const auto cancel=std::make_shared<std::atomic<bool>>(false);smartAnalysisCancel=cancel;
    const auto signature=before.signature;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    operationMessage=juce::String::fromUTF8("Analyse des silences : 0 % — Échap pour annuler");repaint();
    smartAnalysisPool.addJob([safe,cancel,signature,selection,jobs=std::move(jobs),settings,fadeMs,total,automatic]() mutable{
        bool ok=true;std::uint64_t processed=0;int last=-1;
        try{
            for(auto& j:jobs){
                auto config=settings;const auto sample=[&j](int ch,int i){return j.clip.sourceBuffer->getSample(ch,j.sourceStart+i);};
                const int channels=j.clip.sourceBuffer->getNumChannels();
                if(automatic)config.threshold=LibertySmartSilence::noiseThreshold(j.count,j.clip.sourceSampleRate,channels,settings.threshold,sample,cancel.get());
                config.adaptiveNoise=automatic;
                j.threshold=config.threshold;
                if(!LibertySmartSilence::detect(j.count,j.clip.sourceSampleRate,channels,config,sample,j.cuts,cancel.get())){ok=false;break;}
                const double rate=j.clip.sourceSampleRate;
                // Do not remove any part of the existing edge fades.
                j.cuts.erase(std::remove_if(j.cuts.begin(),j.cuts.end(),[&](const auto& c){
                    return c.start/rate<j.clip.fadeInSeconds||c.end/rate>j.clip.lengthSeconds-j.clip.fadeOutSeconds+1.e-8;
                }),j.cuts.end());
                for(auto& c:j.cuts)c=LibertySmartSilence::alignInward(c,j.count,channels,(int)(rate*.005),
                    std::min(c.end-c.start,(int)std::ceil(rate*.02)),sample);
                for(int i=0;i<j.count;++i){
                    if((i&1023)==0&&cancel->load()){ok=false;break;}
                    auto& peak=j.waveform[(size_t)((std::uint64_t)i*j.waveform.size()/j.count)];
                    for(int ch=0;ch<channels;++ch)peak=std::max(peak,std::abs(sample(ch,i)));
                }
                if(!ok)break;
                processed+=j.count;const int p=(int)(processed*100/total);
                if(p/5!=last/5){last=p;juce::MessageManager::callAsync([safe,cancel,p]{
                    if(safe&&!safe->stopped.load()&&safe->smartAnalysisCancel==cancel&&!cancel->load()){
                        safe->operationMessage=juce::String::fromUTF8("Analyse des silences : ")+juce::String(p)+" %";safe->repaint();
                    }
                });}
            }
        }catch(...){ok=false;}
        juce::MessageManager::callAsync([safe,cancel,signature,selection,jobs=std::move(jobs),fadeMs,ok]() mutable{
            if(!safe||safe->stopped.load()||safe->smartAnalysisCancel!=cancel)return;
            safe->smartAnalysisCancel.reset();safe->operationMessage.clear();safe->repaint();
            if(!ok||cancel->load()||safe->pendingEdit||safe->selectedAudio!=selection||
               safe->captureArrangement().signature!=signature)return;
            auto* panel=new SilencePreviewPanel(std::move(jobs),[safe,signature,selection,fadeMs](const std::vector<SilenceJob>& plan){
                return safe&&!safe->stopped.load()&&safe->applySilencePlan(plan,signature,selection,fadeMs);
            },[safe]()->AudioEngine*{return safe?&safe->owner.audioEngine:nullptr;},fadeMs);
            juce::DialogWindow::LaunchOptions options;
            options.dialogTitle="LIBERTY — SMART SILENCE EDITOR";options.dialogBackgroundColour=juce::Colour(0xff101c2b);
            options.useNativeTitleBar=false;options.escapeKeyTriggersCloseButton=true;options.resizable=false;
            safe->silencePreview=panel;
            options.componentToCentreAround=&safe->owner;options.content.setOwned(panel);options.launchAsync();
        });
    });return true;
}
static juce::File silencePresetFile(){
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Liberty Music Software").getChildFile("Liberty DAW").getChildFile("SmartSilencePersonal.xml");
}
void showSilenceSettings(){
    auto* dialog=new juce::AlertWindow("SMART SILENCE ULTIMATE",juce::String::fromUTF8("Analyse avant modification. Mémoriser enregistre les réglages personnels."),juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("threshold","-55",juce::String::fromUTF8("Seuil (-90 à -10 dBFS)"));
    dialog->addTextEditor("minimum","250",juce::String::fromUTF8("Durée minimale (20 à 10000 ms)"));
    dialog->addTextEditor("before","40",juce::String::fromUTF8("Marge avant (0 à 500 ms)"));
    dialog->addTextEditor("after","40",juce::String::fromUTF8("Marge après (0 à 500 ms)"));
    dialog->addComboBox("mode",juce::StringArray{"Manuel","Voix","Batterie","Guitare","Acoustique","Podcast","Percussions","Ambiance",juce::String::fromUTF8("Réverbération")},juce::String::fromUTF8("Profil"));
    dialog->addComboBox("automatic",juce::StringArray{"Non","Oui"},juce::String::fromUTF8("Seuil automatique"));
    dialog->addTextEditor("hysteresis","6",juce::String::fromUTF8("Hystérésis (0 à 18 dB)"));
    dialog->addTextEditor("fade","5",juce::String::fromUTF8("Fondus (0 à 50 ms)"));
    dialog->getComboBoxComponent("mode")->setSelectedId(1,juce::dontSendNotification);
    dialog->getComboBoxComponent("automatic")->setSelectedId(1,juce::dontSendNotification);
    const auto file=silencePresetFile();
    if(file.existsAsFile()&&file.getSize()<=16384){
        const auto xml=juce::XmlDocument::parse(file);
        if(xml&&xml->hasTagName("SmartSilencePersonal")&&xml->getIntAttribute("version")==1){
            for(const char* key:{"threshold","minimum","before","after","hysteresis","fade"})
                if(xml->hasAttribute(key))dialog->getTextEditor(key)->setText(xml->getStringAttribute(key).substring(0,32),false);
            dialog->getComboBoxComponent("mode")->setSelectedId(std::clamp(xml->getIntAttribute("mode",1),1,9),juce::dontSendNotification);
            dialog->getComboBoxComponent("automatic")->setSelectedId(xml->getBoolAttribute("automatic")?2:1,juce::dontSendNotification);
        }
    }
    dialog->addButton("Analyser",1,juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton(juce::String::fromUTF8("Mémoriser"),2);
    dialog->addButton("Annuler",0,juce::KeyPress(juce::KeyPress::escapeKey));
    const auto selection=selectedAudio;juce::Component::SafePointer<MultiMidiClipController> safe(this);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,selection](int result){
        std::unique_ptr<juce::AlertWindow> owned(dialog);
        if((result!=1&&result!=2)||!safe||safe->selectedAudio!=selection)return;
        bool ok=false;
        try{
            auto number=[&](const char* key){const auto s=owned->getTextEditorContents(key).trim().replaceCharacter(',','.').toStdString();size_t used=0;const double v=std::stod(s,&used);if(used!=s.size()||!std::isfinite(v))throw std::runtime_error("input");return v;};
            LibertySmartSilence::Settings settings{number("threshold"),number("minimum"),40.,number("hysteresis")};
            settings.beforeMs=number("before");settings.afterMs=number("after");
            const int mode=owned->getComboBoxComponent("mode")->getSelectedId();
            const bool automatic=owned->getComboBoxComponent("automatic")->getSelectedId()==2;
            const double fade=number("fade");
            if(settings.threshold<-90.||settings.threshold>-10.||settings.minimumMs<20.||settings.minimumMs>10000.||
               settings.beforeMs<0.||settings.beforeMs>500.||settings.afterMs<0.||settings.afterMs>500.||
               settings.hysteresisDb<0.||settings.hysteresisDb>18.||fade<0.||fade>50.||mode<1||mode>9)
                throw std::runtime_error("preset bounds");
            if(result==2){
                juce::XmlElement xml("SmartSilencePersonal");xml.setAttribute("version",1);
                xml.setAttribute("threshold",settings.threshold);xml.setAttribute("minimum",settings.minimumMs);
                xml.setAttribute("before",settings.beforeMs);xml.setAttribute("after",settings.afterMs);
                xml.setAttribute("hysteresis",settings.hysteresisDb);xml.setAttribute("fade",fade);
                xml.setAttribute("mode",mode);xml.setAttribute("automatic",automatic);
                const auto file=silencePresetFile();
                const bool saved=file.getParentDirectory().createDirectory().wasOk()&&file.replaceWithText(xml.toString());
                safe->operationMessage=juce::String::fromUTF8(saved?"Réglages personnels mémorisés":"Échec de la mémorisation");safe->repaint();return;
            }
            settings=LibertySmartSilence::factoryProfile(settings,mode);
            if(settings.threshold>=-90&&settings.threshold<=-10&&settings.minimumMs>=20&&settings.minimumMs<=10000&&settings.beforeMs>=0&&settings.beforeMs<=500&&settings.afterMs>=0&&settings.afterMs<=500&&settings.hysteresisDb>=0&&settings.hysteresisDb<=18)
                ok=safe->startSilenceAnalysis(settings,fade,automatic);
        }catch(...){}
        if(!ok){safe->operationMessage=juce::String::fromUTF8("Analyse impossible : paramètres ou clips non pris en charge");safe->repaint();}
    }),false);
}
void showPrecisionValueDialog(int command){
    const auto label=juce::String::fromUTF8(command==35||command==36?"Cible LUFS source (-36 à 0), plafond estimé -1 dBTP":command==24?"Gain absolu en dB (-60 à +12)":command==27?"Durée de chaque fondu en secondes":command==33||command==34?"Cible RMS source en dBFS (-60 à 0)":"Cible Peak source en dBFS (-60 à 0)");
    auto* dialog=new juce::AlertWindow(juce::String::fromUTF8("PRÉCISION COLLECTIVE"),label,juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("value",command==35||command==36?"-23":command==24?"0":command==27?"0.01":command==33||command==34?"-18":"-1");
    dialog->addButton("Appliquer",1,juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton("Annuler",0,juce::KeyPress(juce::KeyPress::escapeKey));
    const auto selection=selectedAudio;const auto midiSelection=selectedClipIds;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,command,selection,midiSelection](int result){
        std::unique_ptr<juce::AlertWindow> owned(dialog);
        if(result!=1||!safe||safe->selectedAudio!=selection||safe->selectedClipIds!=midiSelection)return;
        bool ok=false;
        try{
            const auto input=owned->getTextEditorContents("value").trim().replaceCharacter(',','.').toStdString();
            size_t used=0;const double value=std::stod(input,&used);
            if(used==input.size())ok=command==35||command==36?safe->startSmartAudioAnalysis(command,value):safe->applyGroupClipOperation(command,value);
        }catch(...){}
        if(!ok){safe->operationMessage=juce::String::fromUTF8("Valeur invalide ou opération impossible — clips conservés");safe->repaint();}
    }),false);
}
void showGroupValueDialog(int command){
    const bool gain=command==15,transpose=command==16;
    const auto label=juce::String::fromUTF8(gain?"Gain relatif en dB (-60 à +12)":transpose?"Demi-tons entiers (-48 à +48)":command==26?"TONAL mélodique : durée relative (25 à 400 %), mono":command==25?"TONAL : durée relative (25 à 400 %), notes stables":(command==18||command==24)?"Durée relative en pourcentage (25 à 400)":command==19?"Tempo source commun en BPM (60 à 200)":command==20?"Intensité de quantification (0 à 100 %)":command==23?"Pitch Shift vocal, formants préservés (-12 à +12)":command==22?"Pitch Shift en demi-tons (-12 à +12)":"Durée du fondu en secondes");
    auto* dialog=new juce::AlertWindow(juce::String::fromUTF8("ÉDITION COLLECTIVE"),label,juce::MessageBoxIconType::NoIcon);
    dialog->addTextEditor("value",gain?"0":transpose?"0":(command==18||command==24||command==25||command==26)?"150":command==19?"120":command==20?"75":(command==22||command==23)?"0":"0.05");
    dialog->addButton(juce::String::fromUTF8("Appliquer"),1,juce::KeyPress(juce::KeyPress::returnKey));
    dialog->addButton(juce::String::fromUTF8("Annuler"),0,juce::KeyPress(juce::KeyPress::escapeKey));
    const auto audioSelection=selectedAudio;const auto midiSelection=selectedClipIds;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    dialog->enterModalState(true,juce::ModalCallbackFunction::create(
        [safe,dialog,command,audioSelection,midiSelection](int result){
            std::unique_ptr<juce::AlertWindow> owned(dialog);
            if(result!=1||!safe||safe->selectedAudio!=audioSelection||safe->selectedClipIds!=midiSelection)return;
            bool applied=false;
            try{
                const auto input=owned->getTextEditorContents("value").trim().replaceCharacter(',','.').toStdString();
                size_t used=0;const double value=std::stod(input,&used);
                if(used==input.size())applied=(command>=24&&command<=26)?safe->startAsyncStretch(value,command-24):safe->applyGroupClipOperation(command,value);
            }catch(...){}
            if(!applied){safe->operationMessage=juce::String::fromUTF8("Valeur invalide ou opération impossible");safe->repaint();}
        }),false);
}
juce::ThreadPool rhythmAnalysisPool{1};
bool rhythmAnalysisPending=false;
void analyseSelectionAsync(const std::set<AudioKey>& selection){
    if(rhythmAnalysisPending)return;
    std::vector<AudioClip> clips;
    for(const auto& key:selection){
        if(clips.size()>=12)break;
        for(const auto& clip:owner.audioEngine.getArrangementAudioClips(key.first))
            if(clip.id==key.second){clips.push_back(clip);break;}
    }
    if(clips.empty())return;
    rhythmAnalysisPending=true;
    operationMessage=juce::String::fromUTF8("Analyse rythmique en cours…");repaint();
    const bool truncated=selection.size()>clips.size();
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    rhythmAnalysisPool.addJob([safe,clips=std::move(clips),truncated]{
        juce::String report;
        try{
            for(const auto& clip:clips){
                const auto result=AudioEngine::analyseRawClipRhythm(clip);
                report+=clip.sourceName+" : "+juce::String((int)result.transients.size())+juce::String::fromUTF8(" transitoires — ");
                report+=result.bpm>0?juce::String(result.bpm,1)+" BPM":juce::String::fromUTF8("tempo incertain ou clip édité");
                report+="\n";
            }
            if(truncated)report+=juce::String::fromUTF8("Analyse limitée aux 12 premiers clips.");
        }catch(...){report=juce::String::fromUTF8("Analyse impossible.");}
        juce::MessageManager::callAsync([safe,report]{
            if(!safe)return;
            safe->rhythmAnalysisPending=false;safe->operationMessage.clear();safe->repaint();
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,juce::String::fromUTF8("Analyse rythmique"),report);
        });
    });
}
// Macro updates stage all affected clips before touching the engine. Each
// edited macro maps an absolute static clip parameter; no cumulative drift.
bool applyGroupMacros(const juce::String& id,const GroupMacros& proposed,bool previewOnly=false){
    if(pendingEdit||!permanentGroups.count(id)||subtreeLocked(id))return false;
    const auto old=permanentGroups.at(id).macros;
    bool gainChanged=false,panChanged=false;double gainDb=0.,panPercent=0.;
    int gainAssignments=0,panAssignments=0;std::set<std::pair<int,int>> midiKeys;
    for(size_t i=0;i<proposed.size();++i){
        const auto& m=proposed[i];if(!m.valid())return false;
        if(m.midiCC>=0&&(!midiKeys.insert({m.midiChannel,m.midiCC}).second||!groupMacroCCAvailable(id,m.midiChannel,m.midiCC)))return false;
        if(m.gain&&++gainAssignments>1)return false;
        if(m.pan&&++panAssignments>1)return false;
        if(m.gainChanged(old[i])){if(gainChanged)return false;gainChanged=true;gainDb=m.gainDb();}
        if(m.panChanged(old[i])){if(panChanged)return false;panChanged=true;panPercent=m.panPercent();}
    }
    const auto keys=hierarchicalMembers({id});
    std::map<int,std::vector<AudioClip>> before,after;
    size_t targets=0;
    auto preview=std::make_shared<AudioEngine::GroupMacroPreview>();
    if(gainChanged||panChanged){
        for(int lane=0;lane<owner.getAudioTrackCount();++lane){
            auto clips=owner.audioEngine.getArrangementAudioClips(lane);
            auto edited=clips;bool touched=false;
            for(auto& clip:edited)if(keys.count(audioGroupKey(clip.id))){
                if(lockedMember(audioGroupKey(clip.id)))return false;
                // Absolute curves replace static parameters at playback.
                if((gainChanged&&clip.gainAutomation&&!clip.gainAutomation->relative)||
                   (panChanged&&clip.panAutomation&&!clip.panAutomation->relative))return false;
                if(gainChanged)clip.clipGain=(float)std::pow(10.,gainDb/20.);
                if(panChanged)clip.clipPan=(float)(panPercent/100.);
                if(!AudioEngine::validAudioClip(clip))return false;
                if(previewOnly)(*preview)[clip.id]={gainChanged,panChanged,clip.clipGain,clip.clipPan};
                ++targets;touched=true;
            }
            if(touched){before.emplace(lane,std::move(clips));after.emplace(lane,std::move(edited));}
        }
        if(targets==0)return false;
    }
    if(previewOnly){owner.audioEngine.setGroupMacroPreview(preview->empty()?std::shared_ptr<const AudioEngine::GroupMacroPreview>{}:preview);return true;}
    beginArrangementEdit(true);std::vector<int> published;
    for(const auto& lane:after){
        if(!owner.audioEngine.replaceArrangementAudioClips(lane.first,lane.second)){
            for(int t:published){owner.audioEngine.replaceArrangementAudioClips(t,before.at(t));refreshAudio(t);}
            finishArrangementEdit();return false;
        }
        published.push_back(lane.first);refreshAudio(lane.first);
    }
    permanentGroups.at(id).macros=proposed;finishArrangementEdit();owner.repaint();repaint();return true;
}
class GroupMacroPanel final:public juce::Component,private juce::Timer{
    GroupMacros draft;
    std::array<juce::Slider,8> knobs;
    juce::ComboBox slot,colour;
    juce::TextEditor name;
    juce::ToggleButton gain{"Gain"},pan{"Panoramique"},invertGain{"Inverser"},invertPan{"Inverser"};
    juce::Slider gainMin,gainMax,panMin,panMax;
    juce::TextButton apply{"Appliquer"},cancel{"Annuler"},storeA{"Mémoriser A"},storeB{"Mémoriser B"},recallA{"A"},recallB{"B"};
    juce::Slider morph;
    juce::Label previewStatus;
    std::function<bool(const GroupMacros&)> callback,previewCallback;
    std::function<void()> clearPreview;
    std::function<std::uint64_t()> readLearn;
    std::function<std::uint64_t(int,int,int)> readCC;
    std::function<bool(int,int)> ccAvailable;
    std::array<std::uint64_t,8> lastCC{};
    std::uint64_t lastLearn=0;
    int learning=-1;
    bool loading=false;
    void resetCC(size_t i){
        const auto& m=draft[i];lastCC[i]=readCC&&m.midiCC>=0?readCC(m.midiChannel,m.midiCC,m.midiRelative?m.midiRelativeFormat:0):0;
    }
    bool assignCC(size_t i,int channel,int cc){
        if(i>=draft.size()||channel<1||channel>16||cc<0||cc>127)return false;
        if(ccAvailable&&!ccAvailable(channel,cc))return false;
        for(size_t j=0;j<draft.size();++j)if(j!=i&&draft[j].midiChannel==channel&&draft[j].midiCC==cc)return false;
        draft[i].midiChannel=channel;draft[i].midiCC=cc;resetCC(i);refreshKnobs();return true;
    }
    void timerCallback()override{
        if(!readLearn||!readCC)return;
        const auto event=readLearn();
        if(learning>=0&&event!=0&&event!=lastLearn){
            const int channel=(int)((event>>16)&255),cc=(int)((event>>8)&255);
            const auto slot=(size_t)learning;learning=-1;
            const bool ok=assignCC(slot,channel,cc);
            previewStatus.setText(juce::String::fromUTF8(ok?"MIDI Learn : assignation enregistrable":"MIDI Learn : contrôleur déjà assigné"),juce::dontSendNotification);
        }
        lastLearn=event;bool changed=false;
        for(size_t i=0;i<draft.size();++i){
            auto& m=draft[i];if(m.midiCC<0)continue;
            const auto word=readCC(m.midiChannel,m.midiCC,m.midiRelative?m.midiRelativeFormat:0),old=lastCC[i];lastCC[i]=word;
            if(word==old||word==0||(!m.gain&&!m.pan))continue;
            if(ccAvailable&&!ccAvailable(m.midiChannel,m.midiCC))continue;
            const double value=groupMacroMidiValue(m,word,old);
            if(std::abs(value-m.value)>1.e-9){m.value=value;knobs[i].setValue(value*100.,juce::dontSendNotification);changed=true;}
        }
        if(changed)audition();
    }
    void openMacroMenu(size_t i){
        juce::PopupMenu menu;const auto& m=draft[i];
        menu.addItem(1,"MIDI Learn",readLearn!=nullptr);
        menu.addItem(2,juce::String::fromUTF8("Supprimer l’assignation MIDI"),m.midiCC>=0);
        menu.addItem(3,"MIDI absolu",true,!m.midiRelative);menu.addItem(4,juce::String::fromUTF8("MIDI relatif (complément à deux)"),true,m.midiRelative&&m.midiRelativeFormat==0);
        menu.addItem(5,"MIDI relatif (signe et amplitude)",true,m.midiRelative&&m.midiRelativeFormat==1);
        menu.addSeparator();juce::PopupMenu curves;
        const juce::String names[]={"Linéaire","Quadratique","Courbe en S","Exponentielle","Logarithmique"};
        for(int k=0;k<5;++k)curves.addItem(10+k,names[k],true,m.response==k);
        menu.addSubMenu(juce::String::fromUTF8("Courbe de réponse"),curves);
        juce::Component::SafePointer<GroupMacroPanel> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&knobs[i]),[safe,i](int result){
            if(!safe||result==0)return;
            auto& macro=safe->draft[i];
            if(result==1){safe->learning=(int)i;safe->lastLearn=safe->readLearn();
                safe->previewStatus.setText(juce::String::fromUTF8("MIDI Learn : bougez un contrôleur CC"),juce::dontSendNotification);}
            else if(result==2){macro.midiChannel=0;macro.midiCC=-1;safe->learning=-1;safe->resetCC(i);}
            else if(result>=3&&result<=5){macro.midiRelative=result!=3;macro.midiRelativeFormat=result==5?1:0;safe->resetCC(i);}
            else if(result>=10&&result<=14){macro.response=result-10;safe->audition();}
            safe->refreshKnobs();
        });
    }
    bool hasState(bool b)const{return std::all_of(draft.begin(),draft.end(),[b](const auto& m){return (b?m.stateB:m.stateA)>=0.;});}
    void audition(){
        if(loading||!previewCallback)return;
        const bool ok=previewCallback(draft);
        if(!ok&&clearPreview)clearPreview();
        previewStatus.setText(juce::String::fromUTF8(ok?"Aperçu audio":"Aperçu indisponible : conflit ou projet modifié"),juce::dontSendNotification);
    }
    void recall(double t){
        if((t==0.&&!hasState(false))||(t==1.&&!hasState(true))||(t>0.&&t<1.&&(!hasState(false)||!hasState(true))))return;
        loading=true;
        for(size_t i=0;i<draft.size();++i){
            auto& m=draft[i];m.value=t==0.?m.stateA:t==1.?m.stateB:m.stateA+(m.stateB-m.stateA)*t;
            knobs[i].setValue(m.value*100.,juce::dontSendNotification);
        }
        morph.setValue(t*100.,juce::dontSendNotification);loading=false;audition();
    }
    void updateStates(){recallA.setEnabled(hasState(false));recallB.setEnabled(hasState(true));morph.setEnabled(hasState(false)&&hasState(true));}
    void store(bool b){for(auto& m:draft){if(b)m.stateB=m.value;else m.stateA=m.value;}updateStates();}
    int current()const{return juce::jlimit(0,7,slot.getSelectedId()-1);}
    void readControls(){
        if(loading)return;
        auto& m=draft[(size_t)current()];
        m.name=name.getText().trim().substring(0,32);m.colour=std::max(0,colour.getSelectedId()-1);
        m.gain=gain.getToggleState();m.pan=pan.getToggleState();
        m.invertGain=invertGain.getToggleState();m.invertPan=invertPan.getToggleState();
        m.gainMin=gainMin.getValue();m.gainMax=gainMax.getValue();
        m.panMin=panMin.getValue();m.panMax=panMax.getValue();
        refreshKnobs();audition();
    }
    void refreshKnobs(){
        for(size_t i=0;i<knobs.size();++i){
            auto& m=draft[i];
            knobs[i].setColour(juce::Slider::rotarySliderFillColourId,permanentGroupColour(m.colour));
            knobs[i].setEnabled(true); // allow MIDI Learn on every slot, even before parameter assignment
            knobs[i].setTooltip(m.midiCC<0?juce::String::fromUTF8("Clic droit : MIDI Learn / courbe"):"CC "+juce::String(m.midiCC)+" / CH "+juce::String(m.midiChannel));
        }
        repaint();
    }
    void loadControls(){
        loading=true;const auto& m=draft[(size_t)current()];
        name.setText(m.name,false);colour.setSelectedId(m.colour+1,juce::dontSendNotification);
        gain.setToggleState(m.gain,juce::dontSendNotification);pan.setToggleState(m.pan,juce::dontSendNotification);
        invertGain.setToggleState(m.invertGain,juce::dontSendNotification);invertPan.setToggleState(m.invertPan,juce::dontSendNotification);
        gainMin.setValue(m.gainMin,juce::dontSendNotification);gainMax.setValue(m.gainMax,juce::dontSendNotification);
        panMin.setValue(m.panMin,juce::dontSendNotification);panMax.setValue(m.panMax,juce::dontSendNotification);
        loading=false;refreshKnobs();
    }
    void close(){if(auto* d=findParentComponentOfClass<juce::DialogWindow>())d->exitModalState(0);}
public:
    GroupMacroPanel(const GroupMacros& initial,std::function<bool(const GroupMacros&)> cb,std::function<bool(const GroupMacros&)> preview={},std::function<void()> clear={},std::function<std::uint64_t()> learn={},std::function<std::uint64_t(int,int,int)> cc={},std::function<bool(int,int)> available={}):draft(initial),callback(std::move(cb)),previewCallback(std::move(preview)),clearPreview(std::move(clear)),readLearn(std::move(learn)),readCC(std::move(cc)),ccAvailable(std::move(available)){
        for(size_t i=0;i<knobs.size();++i){
            auto& k=knobs[i];slot.addItem("Macro "+juce::String((int)i+1),(int)i+1);
            k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);k.setRange(0.,100.,.1);
            k.setPopupMenuEnabled(false);k.addMouseListener(this,false);
            k.setTextBoxStyle(juce::Slider::TextBoxBelow,false,70,22);
            k.setTextValueSuffix(" %");k.setValue(draft[i].value*100.,juce::dontSendNotification);
            k.setColour(juce::Slider::rotarySliderOutlineColourId,juce::Colour(0xff34485b));
            k.onValueChange=[this,i]{if(!loading){draft[i].value=knobs[i].getValue()/100.;audition();}};addAndMakeVisible(k);
        }
        for(int i=0;i<32;++i)colour.addItem("Couleur "+juce::String(i+1),i+1);
        name.setInputRestrictions(32);name.setTextToShowWhenEmpty("Nom de la macro",juce::Colour(0xff8ca5b7));
        for(auto* c:std::initializer_list<juce::Component*>{&slot,&colour,&name,&gain,&pan,&invertGain,&invertPan,&gainMin,&gainMax,&panMin,&panMax,&apply,&cancel,&storeA,&storeB,&recallA,&recallB,&morph,&previewStatus})addAndMakeVisible(c);
        auto range=[this](juce::Slider& k,double lo,double hi,const juce::String& unit){
            k.setSliderStyle(juce::Slider::LinearHorizontal);k.setRange(lo,hi,.1);k.setTextBoxStyle(juce::Slider::TextBoxRight,false,70,24);
            k.setTextValueSuffix(unit);k.onValueChange=[this]{readControls();};
        };
        range(gainMin,-60.,12.," dB");range(gainMax,-60.,12.," dB");
        range(panMin,-100.,100.," %");range(panMax,-100.,100.," %");
        slot.setSelectedId(1,juce::dontSendNotification);slot.onChange=[this]{loadControls();};
        name.onTextChange=[this]{readControls();};colour.onChange=[this]{readControls();};
        for(auto* toggle:{&gain,&pan,&invertGain,&invertPan})toggle->onClick=[this]{readControls();};
        apply.onClick=[this]{readControls();if(callback&&callback(draft))close();
            else juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,"Macros",
                juce::String::fromUTF8("Valeurs invalides, conflit de cibles, automation absolue ou projet modifié."));};
        storeA.onClick=[this]{store(false);};storeB.onClick=[this]{store(true);};
        recallA.onClick=[this]{recall(0.);};recallB.onClick=[this]{recall(1.);};
        morph.setSliderStyle(juce::Slider::LinearHorizontal);morph.setRange(0.,100.,.1);morph.setTextBoxStyle(juce::Slider::TextBoxRight,false,70,24);morph.setTextValueSuffix(" %");
        morph.onValueChange=[this]{recall(morph.getValue()/100.);};
        cancel.onClick=[this]{close();};setSize(800,444);loadControls();updateStates();
        if(readLearn&&readCC){lastLearn=readLearn();for(size_t i=0;i<draft.size();++i)resetCC(i);startTimerHz(30);}
    }
    ~GroupMacroPanel()override{stopTimer();for(auto& k:knobs)k.removeMouseListener(this);if(clearPreview)clearPreview();}
    void mouseDown(const juce::MouseEvent& event)override{
        if(!event.mods.isPopupMenu())return;
        for(size_t i=0;i<knobs.size();++i)if(event.eventComponent==&knobs[i]){openMacroMenu(i);return;}
    }
    bool assignCCForTest(size_t i,int ch,int cc){return assignCC(i,ch,cc);}
    void pollMidiForTest(){timerCallback();}
    void storeForTest(bool b){store(b);}
    void setMacroForTest(int i,double value){knobs[(size_t)i].setValue(value*100.,juce::sendNotificationSync);}
    void morphForTest(double value){recall(value);}
    GroupMacros macrosForTest()const{return draft;}
    void resized()override{
        for(size_t i=0;i<knobs.size();++i)knobs[i].setBounds(16+(int)i*96,42,92,112);
        slot.setBounds(16,176,160,28);name.setBounds(186,176,340,28);colour.setBounds(536,176,248,28);
        gain.setBounds(16,220,112,28);gainMin.setBounds(160,220,236,28);gainMax.setBounds(432,220,236,28);invertGain.setBounds(682,220,102,28);
        pan.setBounds(16,262,112,28);panMin.setBounds(160,262,236,28);panMax.setBounds(432,262,236,28);invertPan.setBounds(682,262,102,28);
        storeA.setBounds(16,304,124,28);storeB.setBounds(148,304,124,28);recallA.setBounds(284,304,44,28);recallB.setBounds(336,304,44,28);
        morph.setBounds(470,304,314,28);previewStatus.setBounds(16,344,768,26);
        cancel.setBounds(536,396,118,32);apply.setBounds(666,396,118,32);
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffd9eafa));g.setFont(14.f);
        for(size_t i=0;i<draft.size();++i){
            g.setColour(permanentGroupColour(draft[i].colour));
            g.drawFittedText(draft[i].name.isEmpty()?"Macro "+juce::String((int)i+1):draft[i].name,16+(int)i*96,12,92,26,juce::Justification::centred,1);
            const auto& m=draft[i];g.drawFittedText(m.midiCC<0?"MIDI Learn":"CC "+juce::String(m.midiCC)+" / CH "+juce::String(m.midiChannel),16+(int)i*96,154,92,18,juce::Justification::centred,1);
        }
        g.setColour(juce::Colour(0xffd9eafa));g.setFont(12.f);
        g.drawText("Min.",130,220,30,28,juce::Justification::centredLeft);g.drawText("Max.",400,220,32,28,juce::Justification::centredLeft);
        g.drawText("Min.",130,262,30,28,juce::Justification::centredLeft);g.drawText("Max.",400,262,32,28,juce::Justification::centredLeft);
        g.drawText("MORPH A/B",388,304,80,28,juce::Justification::centredLeft);
        g.drawFittedText(juce::String::fromUTF8("Appliquer : enregistrer les réglages et les snapshots. Annuler : supprimer l’aperçu."),16,374,768,20,juce::Justification::centredLeft,1);
    }
    bool layoutValid()const{
        std::vector<juce::Rectangle<int>> bounds;
        for(int i=0;i<getNumChildComponents();++i){
            const auto r=getChildComponent(i)->getBounds();if(r.isEmpty()||!getLocalBounds().contains(r))return false;
            for(const auto& b:bounds)if(b.intersects(r))return false;bounds.push_back(r);
        }
        return true;
    }
};
juce::Component::SafePointer<GroupMacroPanel> groupMacroPanel;
// Read only the indexed physical controls. Consume events during edits and
// modal preview so stale CC values are never replayed on dialog close.
void pollPermanentGroupMacroMidi(std::function<std::uint64_t(int,int,int)> reader={}){
    if(groupMacroMidiRoutes.empty())return;
    const bool suspended=groupMacroPanel||pendingEdit!=nullptr;
    std::map<juce::String,GroupMacros> changed;
    for(auto& entry:groupMacroMidiRoutes){
        auto& route=entry.second;
        const int channel=entry.first/128+1,cc=entry.first%128;
        const auto word=reader?reader(channel,cc,route.format):owner.audioEngine.getGroupMacroCCWord(channel,cc,route.format);
        const auto old=route.last;route.last=word;
        if(suspended||route.conflict||word==old||word==0)continue;
        const auto found=permanentGroups.find(route.group);if(found==permanentGroups.end())continue;
        const auto& m=found->second.macros[route.slot];
        if(m.midiChannel!=channel||m.midiCC!=cc||(!m.gain&&!m.pan)||subtreeLocked(route.group))continue;
        const double next=groupMacroMidiValue(m,word,old);
        if(std::abs(next-m.value)<=1.e-9)continue;
        auto inserted=changed.emplace(route.group,found->second.macros);
        inserted.first->second[route.slot].value=next;
    }
    for(const auto& entry:changed){
        if(!applyGroupMacros(entry.first,entry.second)){
            operationMessage=juce::String::fromUTF8("Macro MIDI : conflit de cibles ou automation absolue");repaint();
        }
    }
}
void showGroupMacros(const juce::String& id){
    if(groupMacroPanel||!permanentGroups.count(id)||subtreeLocked(id)||pendingEdit)return;
    const auto signature=captureArrangement().signature;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    auto* panel=new GroupMacroPanel(permanentGroups.at(id).macros,[safe,id,signature](const auto& macros){
        return safe&&!safe->stopped.load()&&safe->captureArrangement().signature==signature&&safe->applyGroupMacros(id,macros);
    },[safe,id,signature](const auto& macros){
        return safe&&!safe->stopped.load()&&safe->captureArrangement().signature==signature&&safe->applyGroupMacros(id,macros,true);
    },[safe]{if(safe)safe->owner.audioEngine.setGroupMacroPreview({});},
    [safe]()->std::uint64_t{return safe&&!safe->stopped.load()?safe->owner.audioEngine.getGroupMacroLearnEvent():0;},
    [safe](int ch,int cc,int format)->std::uint64_t{return safe&&!safe->stopped.load()?safe->owner.audioEngine.getGroupMacroCCWord(ch,cc,format):0;},
    [safe,id](int ch,int cc){return safe&&!safe->stopped.load()&&safe->groupMacroCCAvailable(id,ch,cc);});
    groupMacroPanel=panel;
    juce::DialogWindow::LaunchOptions options;options.dialogTitle=juce::String::fromUTF8("LIBERTY — MACROS DE GROUPE");
    options.dialogBackgroundColour=juce::Colour(0xff101821);options.useNativeTitleBar=false;
    options.escapeKeyTriggersCloseButton=true;options.resizable=false;options.componentToCentreAround=&owner;
    options.content.setOwned(panel);options.launchAsync();
}
class PermanentGroupManager final:public juce::Component{
    juce::Component::SafePointer<MultiMidiClipController> controller;
    juce::TextEditor search,name;
    juce::ComboBox filter,colour;
    juce::Label groupPageLabel,memberPageLabel,status;
    juce::TextButton previous{"<"},next{">"},memberPrevious{"<"},memberNext{">"},
        choose{juce::String::fromUTF8("Sélectionner")},chooseAll{juce::String::fromUTF8("Tout sélectionner")},locate{"Localiser"},properties{"Appliquer"},
        parentButton{juce::String::fromUTF8("Parent…")},fold{juce::String::fromUTF8("Replier")},containerButton{"+ Conteneur"},presetButton{juce::String::fromUTF8("Modèles…")},controlButton{juce::String::fromUTF8("Contrôles…")},automationButton{"Automation"},macroButton{"Macros"},soloButton{"Solo"},isolateButton{"Isoler"},lock{"Verrouiller"},duplicate{"Dupliquer"},mute{"Muet"},unmute{juce::String::fromUTF8("Réactiver")},dissolve{"Dissocier"},closeButton{"Fermer"};
    std::array<juce::TextButton,8> rows;
    std::vector<juce::String> ids;
    std::vector<GroupTreeRow> treeRows;
    std::set<juce::String> collapsed;
    bool treeMode=false;
    std::vector<GroupMemberView> members;
    juce::String selected,draggedGroup;
    std::unique_ptr<juce::FileChooser> structureChooser;
    int page=0,memberPage=0;
    static int pages(size_t count){return std::max(1,(int)((count+7)/8));}
    void refresh(bool resetName=true){
        if(!controller||controller->stopped.load())return;
        treeMode=search.getText().trim().isEmpty()&&filter.getSelectedId()==1;
        treeRows.clear();
        if(treeMode){
            treeRows=controller->visiblePermanentGroupTree(collapsed);ids.clear();
            for(const auto& row:treeRows)ids.push_back(row.id);
        }else ids=controller->matchingPermanentGroups(search.getText(),filter.getSelectedId()-2);
        if(std::find(ids.begin(),ids.end(),selected)==ids.end()){selected=ids.empty()?juce::String{}:ids.front();memberPage=0;}
        page=std::clamp(page,0,pages(ids.size())-1);
        if(resetName&&selected.isNotEmpty()){
            const auto it=std::find(ids.begin(),ids.end(),selected);if(it!=ids.end())page=(int)std::distance(ids.begin(),it)/8;
        }
        groupPageLabel.setText(juce::String(page+1)+" / "+juce::String(pages(ids.size())),juce::dontSendNotification);
        previous.setEnabled(page>0);next.setEnabled(page+1<pages(ids.size()));
        for(int i=0;i<8;++i){
            auto& button=rows[(size_t)i];const size_t index=(size_t)(page*8+i);const bool exists=index<ids.size();
            button.setVisible(exists);
            if(exists){const auto& id=ids[index];const auto& g=controller->permanentGroups.at(id);
                const auto parent=g.parent.isNotEmpty()&&controller->permanentGroups.count(g.parent)?controller->permanentGroups.at(g.parent).name:juce::String{};
                juce::String prefix;
                if(treeMode){
                    const auto& row=treeRows[index];
                    for(int d=0;d<std::min(row.depth,8);++d)prefix+="  ";
                    prefix+=row.hasChildren?(collapsed.count(id)?"+ ":"- "):"  ";
                }else if(parent.isNotEmpty())prefix=parent+" / ";
                button.setButtonText(prefix+juce::String(controller->groupLocked(id)?"[V] ":"")+(g.container?"[C] ":"")+g.name+"  ("+juce::String((int)g.members.size())+")");
                button.setColour(juce::TextButton::buttonColourId,permanentGroupColour(g.colour).darker(id==selected?.25f:1.0f));
                button.setColour(juce::TextButton::textColourOffId,juce::Colours::white);
            }
        }
        members=selected.isEmpty()?std::vector<GroupMemberView>{}:controller->permanentMemberViews({selected});
        memberPage=std::clamp(memberPage,0,pages(members.size())-1);
        memberPageLabel.setText(juce::String(memberPage+1)+" / "+juce::String(pages(members.size())),juce::dontSendNotification);
        memberPrevious.setEnabled(memberPage>0);memberNext.setEnabled(memberPage+1<pages(members.size()));
        const bool has=selected.isNotEmpty();const bool locked=has&&controller->subtreeLocked(selected);
        const auto selectedRow=std::find_if(treeRows.begin(),treeRows.end(),[&](const auto& row){return row.id==selected;});
        fold.setEnabled(treeMode&&selectedRow!=treeRows.end()&&selectedRow->hasChildren);
        fold.setButtonText(juce::String::fromUTF8(collapsed.count(selected)?"Déplier":"Replier"));
        name.setEnabled(has&&!locked);colour.setEnabled(has&&!locked);
        if(resetName){name.setText(has?controller->permanentGroups.at(selected).name:juce::String{},false);
            colour.setSelectedId(has?controller->permanentGroups.at(selected).colour+1:0,juce::dontSendNotification);}
        choose.setEnabled(has&&!members.empty());chooseAll.setEnabled(!ids.empty());locate.setEnabled(has&&!members.empty());
        containerButton.setEnabled(controller->permanentGroups.size()<4096);lock.setEnabled(has&&!controller->groupLocked(has?controller->permanentGroups.at(selected).parent:juce::String{}));parentButton.setEnabled(has&&!locked);
        for(auto* button:{&properties,&dissolve})button->setEnabled(has&&!locked);
        for(auto* button:{&duplicate,&mute,&unmute,&controlButton})button->setEnabled(has&&!locked&&!members.empty());
        bool audible=false;
        if(has)for(const auto& member:members)
            if(member.key.startsWith("audio:")||member.row>=controller->owner.getAudioTrackCount()+controller->owner.getMidiTrackCount()){audible=true;break;}
        const bool audioMember=std::any_of(members.begin(),members.end(),[](const auto& m){return m.key.startsWith("audio:");});
        automationButton.setEnabled(has&&!locked&&audioMember);
        macroButton.setEnabled(has&&!locked&&audioMember);
        soloButton.setEnabled(audible);isolateButton.setEnabled(audible||!controller->auditionGroups.empty());
        const bool soloOn=has&&controller->auditionGroups.count(selected)&&!controller->isolationMode;
        const bool isolationOn=controller->isolationMode&&!controller->auditionGroups.empty();
        soloButton.setColour(juce::TextButton::buttonColourId,juce::Colour(soloOn?0xffc59432:0xff24384b));
        isolateButton.setColour(juce::TextButton::buttonColourId,juce::Colour(isolationOn?0xff258eaa:0xff24384b));
        isolateButton.setButtonText(controller->auditionGroups.empty()?"Isoler":"Fin Solo");
        if(!controller->auditionGroups.empty()&&!isolationOn)isolateButton.setButtonText("Fin Solo");
        lock.setButtonText(juce::String::fromUTF8(has&&controller->permanentGroups.at(selected).locked?"Déverrouiller":"Verrouiller"));
        status.setText(juce::String((int)ids.size())+juce::String::fromUTF8(" groupes affichés — ")+juce::String((int)members.size())+" membres",juce::dontSendNotification);repaint();
    }
    void act(int action){
        if(!controller||controller->stopped.load()||!controller->permanentGroups.count(selected))return;
        if((action==0||action==1||action==4||action==5||action==6)&&!controller->selectPermanentIds({selected},action==1))return;
        bool ok=true;
        if(action==2)ok=controller->editPermanentGroup(55,name.getText(),colour.getSelectedId()-1,selected);
        else if(action==3)ok=controller->editPermanentGroup(56,{},0,selected);
        else if(action==4){
            // Explicit duplication from the manager creates a group even when
            // automatic grouping gestures are temporarily suspended.
            const bool suspended=controller->groupingSuspended;
            controller->groupingSuspended=false;
            ok=controller->applyGroupClipOperation(10);
            controller->groupingSuspended=suspended;
            if(ok){const auto copied=controller->selectedPermanentGroups();if(copied.size()==1)selected=*copied.begin();}
        }
        else if(action==5||action==6)ok=controller->applyGroupClipOperation(action==5?35:36);
        else if(action==7)ok=controller->editPermanentGroup(57,{},0,selected);
        refresh();if(!ok)status.setText(juce::String::fromUTF8("Opération impossible ou sans changement"),juce::dontSendNotification);
    }
    void revealImportedStructure(const juce::String& root){
        if(root.isEmpty()){status.setText(juce::String::fromUTF8("Modèle invalide ou import refusé"),juce::dontSendNotification);return;}
        search.setText({},false);filter.setSelectedId(1,juce::dontSendNotification);
        selected=root;memberPage=0;refresh();
        status.setText(juce::String::fromUTF8("Structure importée — sans clips"),juce::dontSendNotification);
    }
    static juce::File groupPresetDirectory(){
        const auto folder=juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
            .getChildFile("Liberty Music Software").getChildFile("Group Presets");
        if(folder.createDirectory().wasOk())return folder;
        return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    }
    void chooseStructureFile(bool exporting){
        if(structureChooser||!controller||controller->stopped.load())return;
        juce::String data;
        if(exporting){
            const auto xml=controller->exportGroupStructure(selected);
            if(!xml){status.setText(juce::String::fromUTF8("Structure non exportable"),juce::dontSendNotification);return;}
            data=xml->toString();
        }
        structureChooser=std::make_unique<juce::FileChooser>(
            juce::String::fromUTF8(exporting?"Exporter une structure de groupes":"Importer une structure de groupes"),
            groupPresetDirectory(),"*.xml");
        const int flags=exporting?(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting):
            (juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles);
        juce::Component::SafePointer<PermanentGroupManager> safe(this);
        structureChooser->launchAsync(flags,[safe,exporting,data](const juce::FileChooser& chooser){
            if(!safe)return;
            const auto file=chooser.getResult();
            if(file!=juce::File{}&&safe->controller&&!safe->controller->stopped.load()){
                if(exporting){
                    const bool ok=file.replaceWithText(data);
                    safe->status.setText(juce::String::fromUTF8(ok?"Structure exportée":"Échec de l'exportation"),juce::dontSendNotification);
                }else if(file.existsAsFile()&&file.getSize()>0&&file.getSize()<=1024*1024){
                    // Reject DTD/entity declarations in external XML before parsing.
                    const auto source=file.loadFileAsString();
                    if(source.containsIgnoreCase("<!DOCTYPE")||source.containsIgnoreCase("<!ENTITY"))
                        safe->revealImportedStructure({});
                    else {
                        const auto xml=juce::XmlDocument::parse(source);
                        safe->revealImportedStructure(xml?safe->controller->importGroupStructure(*xml):juce::String{});
                    }
                }else safe->revealImportedStructure({});
            }
            juce::MessageManager::callAsync([safe]{if(safe)safe->structureChooser.reset();});
        });
    }
    void showGroupControls(){
        if(!controller||controller->stopped.load()||!controller->permanentGroups.count(selected)||controller->subtreeLocked(selected))return;
        const auto root=selected;
        const auto keys=controller->hierarchicalMembers({root});
        bool hasAudio=false,hasMidi=false;
        for(const auto& key:keys){hasAudio=hasAudio||key.startsWith("audio:");hasMidi=hasMidi||key.startsWith("midi:");}
        auto* dialog=new juce::AlertWindow(juce::String::fromUTF8("Contrôles collectifs"),
            juce::String::fromUTF8("Gain : -60 à +12 dB. Pan : -100 à +100 %. MIDI : -48 à +48 demi-tons entiers. Modification statique, annulable."),juce::MessageBoxIconType::NoIcon);
        juce::StringArray labels;std::vector<int> commands;
        if(hasAudio){
            labels.add("Gain audio absolu");commands.push_back(37);labels.add("Gain audio relatif");commands.push_back(38);
            labels.add("Panoramique absolu (%)");commands.push_back(40);labels.add("Panoramique relatif (%)");commands.push_back(41);
        }
        if(hasMidi){labels.add(juce::String::fromUTF8("Transposition MIDI non destructive (demi-tons)"));commands.push_back(39);}
        if(commands.empty()){delete dialog;return;}
        dialog->addComboBox("control",labels,juce::String::fromUTF8("Paramètre"));
        dialog->getComboBoxComponent("control")->setSelectedId(1,juce::dontSendNotification);
        dialog->addTextEditor("value","0", "Valeur");
        dialog->addButton("Appliquer",1,juce::KeyPress(juce::KeyPress::returnKey));
        dialog->addButton("Annuler",0,juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<PermanentGroupManager> safe(this);
        dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,root,keys,commands](int result){
            std::unique_ptr<juce::AlertWindow> owned(dialog);
            if(result!=1||!safe||!safe->controller||safe->controller->stopped.load())return;
            auto* c=safe->controller.getComponent();
            if(!c->permanentGroups.count(root)||c->subtreeLocked(root)||c->hierarchicalMembers({root})!=keys)return;
            const int option=owned->getComboBoxComponent("control")->getSelectedId()-1;
            bool ok=false;
            try{
                const auto input=owned->getTextEditorContents("value").trim().replaceCharacter(',','.').toStdString();
                size_t used=0;const double value=std::stod(input,&used);
                if(option>=0&&option<(int)commands.size()&&used==input.size()&&std::isfinite(value)&&c->selectPermanentIds({root}))
                    ok=c->applyGroupClipOperation(commands[(size_t)option],value);
            }catch(...){}
            safe->refresh();
            safe->status.setText(juce::String::fromUTF8(ok?"Contrôle appliqué":"Valeur invalide ou aucun changement"),juce::dontSendNotification);
        }),false);
    }
    void showStructurePresets(){
        if(!controller||controller->stopped.load())return;
        juce::PopupMenu menu;
        menu.addSectionHeader(juce::String::fromUTF8("Modèles d'usine — structures sans clips"));
        const auto count=controller->permanentGroups.size();
        menu.addItem(1,"Mixage",count<=4090);menu.addItem(2,"Composition",count<=4089);menu.addItem(3,"Mastering",count<=4091);
        menu.addSeparator();
        menu.addItem(4,"Importer XML...",!structureChooser);
        menu.addItem(5,"Exporter la structure XML...",!structureChooser&&controller->permanentGroups.count(selected)!=0);
        juce::Component::SafePointer<PermanentGroupManager> safe(this);
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&presetButton),[safe](int result){
            if(!safe||!safe->controller||safe->controller->stopped.load())return;
            if(result>=1&&result<=3){
                const auto xml=safe->controller->factoryGroupStructure(result);
                if(xml)safe->revealImportedStructure(safe->controller->importGroupStructure(*xml));
            }else if(result==4||result==5)safe->chooseStructureFile(result==5);
        });
    }
    void chooseParent(){
        if(!controller||!controller->permanentGroups.count(selected))return;
        const auto child=selected;
        auto* dialog=new juce::AlertWindow(juce::String::fromUTF8("Hiérarchie des groupes"),"Choisir le groupe parent ou la racine.",juce::MessageBoxIconType::NoIcon);
        juce::StringArray labels{"Racine"};std::vector<juce::String> choices{juce::String{}};
        for(const auto& id:controller->matchingPermanentGroups("",-1))if(controller->validGroupParent(child,id)&&!controller->groupLocked(id)){
            labels.add(controller->permanentGroups.at(id).name);choices.push_back(id);
        }
        dialog->addComboBox("parent",labels,"Parent");
        const auto current=std::find(choices.begin(),choices.end(),controller->permanentGroups.at(child).parent);
        dialog->getComboBoxComponent("parent")->setSelectedId(current==choices.end()?1:(int)std::distance(choices.begin(),current)+1,juce::dontSendNotification);
        dialog->addButton("Appliquer",1);dialog->addButton("Annuler",0,juce::KeyPress(juce::KeyPress::escapeKey));
        juce::Component::SafePointer<PermanentGroupManager> safe(this);
        dialog->enterModalState(true,juce::ModalCallbackFunction::create([safe,dialog,child,choices](int result){
            std::unique_ptr<juce::AlertWindow> owned(dialog);
            if(result!=1||!safe||!safe->controller)return;
            const int choice=owned->getComboBoxComponent("parent")->getSelectedId()-1;
            if(choice<0||choice>=(int)choices.size())return;
            const bool ok=safe->controller->changeGroupParent(child,choices[(size_t)choice]);
            safe->refresh();if(!ok)safe->status.setText(juce::String::fromUTF8("Hiérarchie inchangée ou opération refusée"),juce::dontSendNotification);
        }),false);
    }
public:
    explicit PermanentGroupManager(MultiMidiClipController* c):controller(c){
        for(auto* component:std::initializer_list<juce::Component*>{&search,&name,&filter,&colour,&groupPageLabel,&memberPageLabel,&status,&previous,&next,&memberPrevious,&memberNext,&choose,&chooseAll,&locate,&properties,&lock,&duplicate,&mute,&unmute,&dissolve,&parentButton,&fold,&containerButton,&presetButton,&controlButton,&automationButton,&macroButton,&soloButton,&isolateButton,&closeButton})addAndMakeVisible(component);
        for(size_t i=0;i<rows.size();++i){addAndMakeVisible(rows[i]);rows[i].addMouseListener(this,false);rows[i].onClick=[this,i]{const size_t n=(size_t)page*8+i;if(n<ids.size()){selected=ids[n];memberPage=0;refresh();}};}
        search.setTextToShowWhenEmpty("Rechercher un groupe",juce::Colour(0xff9eb4c5));name.setInputRestrictions(80);
        filter.addItem("Toutes les couleurs",1);filter.addItemList(permanentColourNames(),2);filter.setSelectedId(1,juce::dontSendNotification);
        colour.addItemList(permanentColourNames(),1);
        search.onTextChange=[this]{page=0;selected.clear();refresh();};filter.onChange=[this]{page=0;selected.clear();refresh();};
        previous.onClick=[this]{if(page>0){--page;selected=ids[(size_t)page*8];memberPage=0;refresh();}};
        next.onClick=[this]{if(page+1<pages(ids.size())){++page;selected=ids[(size_t)page*8];memberPage=0;refresh();}};
        memberPrevious.onClick=[this]{--memberPage;refresh(false);};memberNext.onClick=[this]{++memberPage;refresh(false);};
        choose.onClick=[this]{act(0);};locate.onClick=[this]{act(1);};properties.onClick=[this]{act(2);};
        lock.onClick=[this]{act(3);};duplicate.onClick=[this]{act(4);};mute.onClick=[this]{act(5);};unmute.onClick=[this]{act(6);};dissolve.onClick=[this]{act(7);};
        chooseAll.onClick=[this]{if(controller&&!controller->stopped.load())controller->selectPermanentIds(std::set<juce::String>(ids.begin(),ids.end()));};
        presetButton.onClick=[this]{showStructurePresets();};controlButton.onClick=[this]{showGroupControls();};
        macroButton.onClick=[this]{if(controller)controller->showGroupMacros(selected);};
        automationButton.onClick=[this]{
            if(!controller||controller->subtreeLocked(selected)||!controller->selectPermanentIds({selected}))return;
            controller->showClipAutomation(controller->selectedAudio);
        };
        soloButton.onClick=[this]{if(controller){controller->setGroupAudition(selected,false);refresh();}};
        isolateButton.onClick=[this]{if(controller){if(!controller->auditionGroups.empty())controller->clearGroupAudition();else controller->setGroupAudition(selected,true);refresh();}};
        containerButton.onClick=[this]{if(!controller||controller->stopped.load())return;
            const auto id=controller->createPermanentContainer();if(id.isEmpty())return;
            search.setText({},false);filter.setSelectedId(1,juce::dontSendNotification);
            selected=id;memberPage=0;refresh();
        };
        fold.onClick=[this]{if(!treeMode||selected.isEmpty())return;if(!collapsed.erase(selected))collapsed.insert(selected);refresh();};
        parentButton.onClick=[this]{chooseParent();};closeButton.onClick=[this]{close();};setSize(800,464);refresh();
    }
    void mouseDown(const juce::MouseEvent& e)override{
        draggedGroup.clear();
        if(!treeMode||!e.mods.isLeftButtonDown())return;
        for(size_t i=0;i<rows.size();++i)if(e.eventComponent==&rows[i]){
            const size_t n=(size_t)page*8+i;if(n<ids.size())draggedGroup=ids[n];break;
        }
    }
    void mouseUp(const juce::MouseEvent& e)override{
        const auto child=draggedGroup;draggedGroup.clear();
        if(child.isEmpty()||!controller||controller->stopped.load()||!treeMode||!e.mouseWasDraggedSinceMouseDown())return;
        const auto p=e.getEventRelativeTo(this).getPosition();
        for(size_t i=0;i<rows.size();++i){
            const size_t n=(size_t)page*8+i;if(n>=ids.size()||!rows[i].getBounds().contains(p))continue;
            const auto parent=ids[n];if(parent==child)return;
            const bool ok=controller->changeGroupParent(child,parent);
            if(ok){collapsed.erase(parent);selected=child;memberPage=0;}
            refresh();
            if(!ok)status.setText(juce::String::fromUTF8("Déplacement refusé"),juce::dontSendNotification);
            return;
        }
    }
    void close(){if(auto* w=findParentComponentOfClass<juce::DialogWindow>())w->exitModalState(0);}
    void resized()override{
        search.setBounds(16,36,350,28);filter.setBounds(382,36,402,28);fold.setBounds(260,66,106,24);containerButton.setBounds(126,66,126,24);presetButton.setBounds(646,66,138,24);automationButton.setBounds(506,66,132,24);macroButton.setBounds(338,4,94,28);controlButton.setBounds(646,4,138,28);soloButton.setBounds(440,4,90,28);isolateButton.setBounds(538,4,100,28);
        for(int i=0;i<8;++i)rows[(size_t)i].setBounds(16,92+i*27,350,25);
        previous.setBounds(16,310,36,26);groupPageLabel.setBounds(56,310,270,26);next.setBounds(330,310,36,26);
        memberPrevious.setBounds(382,310,36,26);memberPageLabel.setBounds(422,310,322,26);memberNext.setBounds(748,310,36,26);
        name.setBounds(16,344,350,28);colour.setBounds(382,344,270,28);properties.setBounds(660,344,124,28);
        int x=16;for(auto* b:{&choose,&locate,&lock,&duplicate,&mute,&unmute,&dissolve}){b->setBounds(x,380,106,28);x+=110;}
        chooseAll.setBounds(16,422,152,28);parentButton.setBounds(176,422,108,28);status.setBounds(292,422,364,28);closeButton.setBounds(668,422,116,28);
    }
    bool layoutValid()const{
        std::vector<juce::Rectangle<int>> bounds;
        for(int i=0;i<getNumChildComponents();++i){const auto r=getChildComponent(i)->getBounds();
            if(r.isEmpty()||!getLocalBounds().contains(r))return false;
            for(const auto& b:bounds)if(b.intersects(r))return false;
            bounds.push_back(r);
        }
        return true;
    }
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff101821));g.setColour(juce::Colour(0xffd9eafa));g.setFont(16.f);
        g.drawText("PROFESSIONAL GROUP MANAGER",16,4,314,28,juce::Justification::centredLeft);
        g.setFont(13.f);g.drawText("GROUPES",16,66,102,24,juce::Justification::centredLeft);
        g.drawText("MEMBRES",382,66,116,24,juce::Justification::centredLeft);
        for(int i=0;i<8;++i){const auto n=(size_t)(memberPage*8+i);if(n>=members.size())break;
            const auto& m=members[n];const int y=92+i*27;
            g.setColour(juce::Colour(0xff1a2c3e));g.fillRoundedRectangle(382.f,(float)y,402.f,25.f,3.f);
            g.setColour(juce::Colour(0xffd9eafa));g.drawFittedText(m.label+" | P"+juce::String(m.row+1)+" | "+juce::String(m.start,2)+" s",390,y,386,25,juce::Justification::centredLeft,1);
        }
    }
};
juce::Component::SafePointer<PermanentGroupManager> groupManager;
void showPermanentGroupManager(){
    if(groupManager)return;
    auto* panel=new PermanentGroupManager(this);groupManager=panel;
    juce::DialogWindow::LaunchOptions options;options.dialogTitle="LIBERTY - PROFESSIONAL GROUP MANAGER";
    options.dialogBackgroundColour=juce::Colour(0xff101821);options.useNativeTitleBar=false;
    options.escapeKeyTriggersCloseButton=true;options.resizable=false;options.componentToCentreAround=&owner;
    options.content.setOwned(panel);options.launchAsync();
}
bool showGroupClipMenu(juce::Point<int> p){
    if(inlineMidiMode)return false;
    const auto clickedKey=permanentKeyAt(p);
    if(!clickedKey.isEmpty()&&!groupFor(clickedKey).isEmpty()&&!selectionKeys().count(clickedKey))selectPermanentAt(p,false,true);
    if(selectedAudio.empty()&&selectedClipIds.size()<2&&selectedPermanentGroups().empty())return false;
    const int track=audioLaneAt(p);
    bool hit=track>=0&&selectedAudio.count({track,audioAt(p)})!=0;
    if(track<0){
        bool instrument=false;const int index=findClipAt(p,instrument);
        if(index>=0)hit=selectedClipIds.count((instrument?instrumentClips:midiClips)[(size_t)index].id)!=0;
    }
    if(!hit)return false;
    juce::PopupMenu menu;
    const auto ids=selectedPermanentGroups();const bool single=ids.size()==1;
    const bool locked=selectionLocked();
    juce::PopupMenu permanent;
    permanent.addItem(54,juce::String::fromUTF8("Créer un groupe permanent…"),ids.empty()&&selectedAudio.size()+selectedClipIds.size()>=2);
    if(single){
        const auto& g=permanentGroups.at(*ids.begin());
        permanent.addSectionHeader(g.name);
        permanent.addItem(55,juce::String::fromUTF8("Nom et couleur…"),!locked);
        permanent.addItem(56,juce::String::fromUTF8(g.locked?"Déverrouiller":"Verrouiller"));
        permanent.addItem(57,"Dissocier",!locked);
        permanent.addItem(59,juce::String::fromUTF8("Ajouter la sélection au groupe"),!locked);
        permanent.addItem(60,juce::String::fromUTF8("Retirer la sélection du groupe"),!locked&&groupingSuspended);
    }
    permanent.addItem(58,juce::String::fromUTF8("Suspendre le groupement"),true,groupingSuspended);
    permanent.addItem(61,juce::String::fromUTF8("Gestionnaire des groupes…"));
    menu.addSubMenu(juce::String::fromUTF8("Groupes permanents"),permanent);
    const bool group=selectedAudio.size()+selectedClipIds.size()>=2;
    if(group){
    menu.addSectionHeader(juce::String::fromUTF8("ÉDITION COLLECTIVE"));
    menu.addItem(1,juce::String::fromUTF8("Quantifier les positions"),isLibertySnapEnabled()&&getLibertySnapSeconds(owner.tempoBpm)>0);
    menu.addItem(2,juce::String::fromUTF8("Aligner les débuts"));
    menu.addItem(3,juce::String::fromUTF8("Aligner les fins"));
    menu.addItem(4,juce::String::fromUTF8("Distribuer les débuts"),selectedAudio.size()+selectedClipIds.size()>=3);
    menu.addSeparator();
    menu.addItem(5,juce::String::fromUTF8("Gain audio +3 dB"),!selectedAudio.empty());
    menu.addItem(6,juce::String::fromUTF8("Gain audio -3 dB"),!selectedAudio.empty());
    menu.addItem(7,juce::String::fromUTF8("Transposer +1 demi-ton"));
    menu.addItem(8,juce::String::fromUTF8("Transposer -1 demi-ton"));
    juce::PopupMenu advanced;
    advanced.addItem(9,juce::String::fromUTF8("Monter d’une piste"));
    advanced.addItem(10,juce::String::fromUTF8("Descendre d’une piste"));
    advanced.addItem(11,juce::String::fromUTF8("Dupliquer le groupe"));
    advanced.addItem(12,juce::String::fromUTF8("Répéter quatre fois"));
    advanced.addItem(13,juce::String::fromUTF8("Raccourcir d’un pas"));
    advanced.addItem(14,juce::String::fromUTF8("Allonger d’un pas"));
    advanced.addItem(15,juce::String::fromUTF8("Fondu d’entrée…"),!selectedAudio.empty());
    advanced.addItem(18,juce::String::fromUTF8("Fondu de sortie…"),!selectedAudio.empty());
    advanced.addItem(16,juce::String::fromUTF8("Gain audio personnalisé…"),!selectedAudio.empty());
    advanced.addItem(17,juce::String::fromUTF8("Transposition personnalisée…"));
    menu.addSubMenu(juce::String::fromUTF8("Édition avancée"),advanced);
    }else menu.addItem(29,juce::String::fromUTF8("Éditer le clip audio…"));
    juce::PopupMenu precision;
    juce::PopupMenu analysis;
    analysis.addItem(49,juce::String::fromUTF8("Analyser Peak / RMS / LUFS / True Peak…"),!selectedAudio.empty()&&!smartAnalysisCancel);
    analysis.addItem(50,juce::String::fromUTF8("Normaliser LUFS individuellement…"),!selectedAudio.empty()&&!smartAnalysisCancel);
    analysis.addItem(51,juce::String::fromUTF8("Normaliser LUFS collectivement…"),!selectedAudio.empty()&&!smartAnalysisCancel);
    analysis.addItem(53,juce::String::fromUTF8("SMART SILENCE EDITOR…"),!selectedAudio.empty()&&!smartAnalysisCancel);
    analysis.addItem(52,juce::String::fromUTF8("Annuler l’analyse"),smartAnalysisCancel!=nullptr);
    menu.addSubMenu(juce::String::fromUTF8("Analyse audio intelligente"),analysis);
    precision.addItem(46,juce::String::fromUTF8("Inspecteur collectif…"),!selectedAudio.empty());
    precision.addItem(47,juce::String::fromUTF8("Découper à la tête de lecture"),!selectedAudio.empty());
    precision.addItem(48,juce::String::fromUTF8("Sélectionner les clips des pistes concernées"),!selectedAudio.empty());
    precision.addSeparator();
    precision.addItem(37,juce::String::fromUTF8("Gain absolu personnalisé…"),!selectedAudio.empty());
    precision.addItem(38,juce::String::fromUTF8("Normalisation Peak individuelle…"),!selectedAudio.empty());
    precision.addItem(39,juce::String::fromUTF8("Normalisation Peak collective…"),!selectedAudio.empty());
    precision.addItem(40,juce::String::fromUTF8("Normalisation RMS individuelle…"),!selectedAudio.empty());
    precision.addItem(41,juce::String::fromUTF8("Normalisation RMS collective…"),!selectedAudio.empty());
    precision.addItem(42,juce::String::fromUTF8("Fondus symétriques personnalisés…"),!selectedAudio.empty());
    precision.addSeparator();
    precision.addItem(43,juce::String::fromUTF8("Désactiver les clips audio"),!selectedAudio.empty());
    precision.addItem(44,juce::String::fromUTF8("Réactiver les clips audio"),!selectedAudio.empty());
    precision.addItem(45,juce::String::fromUTF8("Inverser la lecture audio"),!selectedAudio.empty());
    precision.addSeparator();
    precision.addItem(31,juce::String::fromUTF8("Gain absolu à 0 dB"),!selectedAudio.empty());
    precision.addItem(32,juce::String::fromUTF8("Normaliser les sources individuellement à -1 dBFS"),!selectedAudio.empty());
    precision.addItem(33,juce::String::fromUTF8("Normaliser les sources ensemble à -1 dBFS"),!selectedAudio.empty());
    precision.addItem(34,juce::String::fromUTF8("Fondus entrée + sortie : 10 ms"),!selectedAudio.empty());
    precision.addItem(35,juce::String::fromUTF8("Courbes d’entrée en S"),!selectedAudio.empty());
    precision.addItem(36,juce::String::fromUTF8("Courbes de sortie en S"),!selectedAudio.empty());
    menu.addSubMenu(juce::String::fromUTF8("Audio — précision collective"),precision);
    menu.addItem(62,juce::String::fromUTF8("Courbes d’automation…"),!selectedAudio.empty()&&!selectionLocked());
    juce::PopupMenu warp;
    warp.addItem(19,juce::String::fromUTF8("Étirement collectif (%)…"),group&&!selectedAudio.empty());
    warp.addItem(20,juce::String::fromUTF8("Synchroniser au tempo du projet…"),group&&!selectedAudio.empty());
    warp.addItem(21,juce::String::fromUTF8("Analyser les transitoires et le tempo"),!selectedAudio.empty());
    warp.addItem(22,juce::String::fromUTF8("Quantifier les transitoires (%)…"),!selectedAudio.empty()&&isLibertySnapEnabled());
    warp.addItem(23,juce::String::fromUTF8("Synchroniser automatiquement"),!selectedAudio.empty());
    warp.addItem(24,juce::String::fromUTF8("Pitch Shift à durée constante…"),!selectedAudio.empty());
    warp.addItem(25,juce::String::fromUTF8("Pitch Shift vocal — formants…"),!selectedAudio.empty());
    warp.addSeparator();
    warp.addItem(26,juce::String::fromUTF8("Étirement en arrière-plan (%)…"),!selectedAudio.empty()&&!asyncStretchCancel);
    warp.addItem(28,juce::String::fromUTF8("TONAL — étirement des notes stables (%)…"),!selectedAudio.empty()&&!asyncStretchCancel);
    warp.addItem(30,juce::String::fromUTF8("TONAL — mélodie et vibrato (%)…"),!selectedAudio.empty()&&!asyncStretchCancel);
    warp.addItem(27,juce::String::fromUTF8("Annuler le rendu"),asyncStretchCancel!=nullptr);
    menu.addSubMenu(juce::String::fromUTF8("Warp et étirement"),warp);
    const auto screen=localPointToGlobal(p);
    const auto audioSelection=selectedAudio;const auto midiSelection=selectedClipIds;
    juce::Component::SafePointer<MultiMidiClipController> safe(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({screen.x,screen.y,1,1}),
        [safe,audioSelection,midiSelection,p](int choice){
            if(!safe||choice<1||choice>62)return;
            if(choice==52){safe->cancelSmartAnalysis();return;}
            if(choice==27){safe->cancelAsyncStretch();return;}
            if(safe->selectedAudio!=audioSelection||safe->selectedClipIds!=midiSelection)return;
            if(choice==62){if(!safe->selectionLocked())safe->showClipAutomation(audioSelection);return;}
            if(choice==61){safe->showPermanentGroupManager();return;}
            if(choice>=54){
                if(choice==54||choice==55)safe->showPermanentProperties(choice==54);
                else if(choice==58){safe->groupingSuspended=!safe->groupingSuspended;if(!safe->groupingSuspended)safe->expandPermanentSelection();safe->repaint();}
                else safe->editPermanentGroup(choice);
                return;
            }
            if(safe->selectionLocked()){safe->operationMessage=juce::String::fromUTF8("Groupe verrouillé");safe->repaint();return;}
            if(choice==53){safe->showSilenceSettings();return;}
            if(choice==49){if(!safe->startSmartAudioAnalysis(0)){safe->operationMessage=juce::String::fromUTF8("Analyse impossible : sélection ou durée non prise en charge");safe->repaint();}return;}
            if(choice==50||choice==51){safe->showPrecisionValueDialog(choice==50?35:36);return;}
            if(choice==46){safe->showCollectiveInspector();return;}
            if(choice==47){if(!safe->splitSelectedAudioAt(safe->owner.audioEngine.getCurrentTimeSeconds())){safe->operationMessage=juce::String::fromUTF8("Aucun clip sélectionné traversé par la tête de lecture");safe->repaint();}return;}
            if(choice==48){safe->selectAudioOnSelectedTracks();return;}
            if(choice>=37&&choice<=42){
                const int commands[]={24,25,26,33,34,27};
                safe->showPrecisionValueDialog(commands[choice-37]);return;
            }
            if(choice>=43){
                if(!safe->applyGroupClipOperation(choice-13)){
                    safe->operationMessage=juce::String::fromUTF8("Opération impossible ou sans changement — clips conservés");safe->repaint();
                }return;
            }
            if(choice>=31){
                const double value=choice==31?0.:choice<=33?-1.:choice==34?.01:2.;
                if(!safe->applyGroupClipOperation(choice-7,value)){
                    safe->operationMessage=juce::String::fromUTF8("Opération impossible ou sans changement — clips conservés");safe->repaint();
                }
                return;
            }
            if(choice==29){safe->showAudioClipEditor(p);return;}
            if(choice==21){safe->analyseSelectionAsync(audioSelection);return;}
            if(choice==26||choice==28||choice==30){safe->showGroupValueDialog(choice==26?24:choice==28?25:26);return;}
            if(choice==22||choice==24||choice==25){safe->showGroupValueDialog(choice==22?20:choice==24?22:23);return;}
            if(choice==23){
                if(!safe->applyGroupClipOperation(21)){
                    safe->operationMessage=juce::String::fromUTF8("Tempo incertain ou synchronisation impossible — clips conservés");safe->repaint();
                }
                return;
            }
            if(choice>=15){safe->showGroupValueDialog(choice-1);return;}
            if(!safe->applyGroupClipOperation(choice-1)){
                safe->operationMessage=juce::String::fromUTF8("Aucune modification collective possible");safe->repaint();
            }
        });
    return true;
}
void eraseArrangementSelection(){
    if(selectionLocked())return;
    syncActiveClip();activeIndex=-1;
    LibertyMidiClipEditing::eraseSelectedClips(midiClips,selectedClipIds);
    LibertyMidiClipEditing::eraseSelectedClips(instrumentClips,selectedClipIds);
    for(int t=0;t<owner.getAudioTrackCount();++t){
        auto clips=owner.audioEngine.getArrangementAudioClips(t);const auto count=clips.size();
        clips.erase(std::remove_if(clips.begin(),clips.end(),[&](const auto& c){return selectedAudio.count({t,c.id})!=0;}),clips.end());
        if(count!=clips.size()&&owner.audioEngine.replaceArrangementAudioClips(t,clips))refreshAudio(t);
    }
    owner.midiEngine.clear();selectedClipIds.clear();selectedAudio.clear();syncPlayback();owner.repaint();repaint();
}
void startGroup(double anchor,float x){
    if(selectionLocked())return;
    syncActiveClip();groupOrigins.clear();audioOrigins.clear();
    for(const auto& c:midiClips)if(selectedClipIds.count(c.id))groupOrigins[c.id]=c.startSeconds;
    for(const auto& c:instrumentClips)if(selectedClipIds.count(c.id))groupOrigins[c.id]=c.startSeconds;
    for(int t=0;t<owner.getAudioTrackCount();++t)for(const auto& c:owner.audioEngine.getArrangementAudioClips(t))
        if(selectedAudio.count({t,c.id}))audioOrigins[{t,c.id}]=c.startSeconds;
    groupMouseX=x;groupAnchorSeconds=anchor;movingGroup=true;
}
bool handleAudioDown(juce::Point<int> p,bool optionDuplicate=false){
    const int t=audioLaneAt(p);if(t<0)return false;
    owner.selectedTrack=t;
    auto clips=owner.audioEngine.getArrangementAudioClips(t);
    const auto crossGrip=crossfadeGripAt(p);
    const auto id=crossGrip.mode!=0?crossGrip.id:audioAt(p);
    auto it=std::find_if(clips.begin(),clips.end(),[&](const auto& c){return c.id==id;});
    const bool hit=it!=clips.end();const double px=getLibertyTimelinePixelsPerSecond();if(px<=0)return true;
    const double seconds=snapPosition((p.x-owner.trackHeaderWidth)/px);
    // Option is meaningful for the body of a clip only. Audio fade grips,
    // crossfades, and the two trim edges keep their established gestures.
    const auto box=hit?audioBounds(t,*it):juce::Rectangle<int>{};
    const int fadeGrip=hit?audioFadeHandleAt(p):0;
    const bool copyBody=optionDuplicate&&activeArrangeTool==0&&hit
        &&fadeGrip==0&&crossGrip.mode==0
        &&p.x>box.getX()+resizeZone
        &&p.x<box.getRight()-resizeZone;
    if(activeArrangeTool==0||activeArrangeTool==1){
        if(hit&&!copyBody&&selectedAudio.count({t,id})&&fadeGrip==0&&crossGrip.mode==0
           &&(activeArrangeTool==1||selectedAudio.size()+selectedClipIds.size()>1)){
            startGroup(it->startSeconds,(float)p.x);return true;
        }
        selectedClipIds.clear();selectedAudio.clear();
        if(activeArrangeTool==1){syncActiveClip();activeIndex=-1;rectangleAnchor=rectangleEnd=p;selectingClips=true;return true;}
    }
    if(activeArrangeTool==3&&hit){
        if(!selectedAudio.count({t,id})){selectedClipIds.clear();selectedAudio.clear();selectedAudio.insert({t,id});}
        eraseArrangementSelection();return true;
    }
    if(hit){
        selectedAudio.clear();selectedClipIds.clear();selectedAudio.insert({t,id});
        if(activeArrangeTool==4){if(!owner.audioEngine.splitArrangementAudioClip(t,id,seconds))operationMessage=juce::String::fromUTF8("Placez la coupe à l’intérieur du clip");}
        else if(activeArrangeTool==5){audioClipboard=*it;audioClipboardValid=true;clipboardValid=false;operationMessage=juce::String::fromUTF8("Clip audio copié — cliquez dans le vide d’une piste audio pour coller");}
        else if(activeArrangeTool==6){it->muted=!it->muted;owner.audioEngine.replaceArrangementAudioClips(t,clips);}
        else if(activeArrangeTool==0||activeArrangeTool==7){
            audioDragOriginal=*it;audioDragTrack=t;audioDragX=p.x;audioDragLength=it->lengthSeconds;
            audioDuplicateId.clear();
            // Only the actual golden grips change a fade; the borders still resize.
            // 12 creates a COPY on first meaningful movement, not on mouseDown.
            audioDragMode=copyBody?12:(activeArrangeTool==7?4:
                (crossGrip.mode!=0?crossGrip.mode:
                 fadeGrip!=0?fadeGrip:
                 p.x<=box.getX()+resizeZone?2:(p.x>=box.getRight()-resizeZone?3:1)));
        }
    }else if(activeArrangeTool==2 || activeArrangeTool==5){
        AudioClip c;
        if(activeArrangeTool==5){
            if(!audioClipboardValid){operationMessage=juce::String::fromUTF8("Copiez d’abord un clip audio pour cette piste");repaint();return true;}
            c=audioClipboard;
        }else {c.lengthSeconds=4*secondsPerMeasure();c.sourceName=juce::String::fromUTF8("Région audio vide");
            c.sourceSampleRate=48000;
            if(!std::isfinite(c.lengthSeconds)||c.lengthSeconds*48000>32000000)return true;
            auto silence=std::make_shared<juce::AudioBuffer<float>>(1,juce::jmax(1,(int)std::llround(c.lengthSeconds*48000)));silence->clear();c.sourceBuffer=silence;
        }
        c.id=juce::Uuid().toString();c.startSeconds=seconds;clips.push_back(c);
        if(owner.audioEngine.replaceArrangementAudioClips(t,clips)){selectedAudio.clear();selectedAudio.insert({t,c.id});operationMessage=juce::String::fromUTF8(activeArrangeTool==5?"Clip audio collé":"Région audio vide créée");}
    }
    refreshAudio(t);return true;
}
void dragAudio(juce::Point<int> p, bool fineFadeAdjustment=false){
    const double px=getLibertyTimelinePixelsPerSecond();if(px<=0)return;
    const double rawDelta=(p.x-audioDragX)/px;
    const double delta=(fineFadeAdjustment && (audioDragMode==8 || audioDragMode==9))
        ? rawDelta*0.2 : rawDelta;const double minimum=juce::jmax(.01,getLibertySnapSeconds(owner.tempoBpm));
    auto clips=owner.audioEngine.getArrangementAudioClips(audioDragTrack);
    if(audioDragMode==12){
        // Lazy duplication: Option-click without moving must not create a
        // region, a new identity, or an Undo transaction.
        if(std::abs(p.x-audioDragX)<3)return;
        const double start=snapPosition(audioDragOriginal.startSeconds+delta);
        if(!std::isfinite(start)||start<0.0
           ||!std::isfinite(start+audioDragOriginal.lengthSeconds))return;
        if(audioDuplicateId.isEmpty()){
            AudioClip copy=audioDragOriginal;
            copy.id=juce::Uuid().toString();
            copy.startSeconds=start;
            if(!AudioEngine::validAudioClip(copy))return;
            clips.push_back(std::move(copy));
            if(!owner.audioEngine.replaceArrangementAudioClips(audioDragTrack,clips))
                return;
            audioDuplicateId=clips.back().id;
        }else{
            auto found=std::find_if(clips.begin(),clips.end(),
                [this](const AudioClip& c){return c.id==audioDuplicateId;});
            if(found==clips.end())return;
            if(std::abs(found->startSeconds-start)<1.e-10)return;
            found->startSeconds=start;
            if(!owner.audioEngine.replaceArrangementAudioClips(audioDragTrack,clips))
                return;
        }
        selectedAudio.clear();selectedClipIds.clear();
        selectedAudio.insert({audioDragTrack,audioDuplicateId});
        operationMessage=juce::String::fromUTF8(
            "Clip audio dupliqué — déplacement avec SNAP");
        refreshAudio(audioDragTrack);
        return;
    }
    for(auto& c:clips)if(c.id==audioDragOriginal.id){
        c=audioDragOriginal;
        if(audioDragMode==8){
            c.fadeInSeconds=juce::jlimit(0.0,c.lengthSeconds,c.fadeInSeconds+delta);
            operationMessage=juce::String::fromUTF8("Fondu d’entrée : ")+juce::String(c.fadeInSeconds,2)+" s";
        }else if(audioDragMode==9){
            c.fadeOutSeconds=juce::jlimit(0.0,c.lengthSeconds,c.fadeOutSeconds-delta);
            operationMessage=juce::String::fromUTF8("Fondu de sortie : ")+juce::String(c.fadeOutSeconds,2)+" s";
        }
        else if(audioDragMode==10||audioDragMode==11){
            const double limit=audioDragOriginal.autoCrossfadeOverlapEnd-audioDragOriginal.autoCrossfadeOverlapStart;
            if(limit<=0.0)break;
            const double original=audioDragOriginal.autoCrossfadeInEnd-audioDragOriginal.autoCrossfadeInStart;
            const double requested=original+(audioDragMode==10?-2.0:2.0)*delta;
            const double adjusted=juce::jlimit(juce::jmin(.01,limit),limit,requested);
            c.crossfadeDurationSeconds=adjusted;
            operationMessage=juce::String::fromUTF8("Durée du fondu croisé : ")+juce::String(adjusted,3)+" s";
        }
        else if(audioDragMode==1)c.startSeconds=snapPosition(c.startSeconds+delta);
        else if(audioDragMode==2){const double end=c.startSeconds+c.lengthSeconds;
            const double start=juce::jlimit(juce::jmax(0.0,c.startSeconds-c.offsetSeconds),juce::jmax(c.startSeconds,end-minimum),snapPosition(c.startSeconds+delta));
            c.offsetSeconds+=start-c.startSeconds;c.startSeconds=start;c.lengthSeconds=end-start;
            if(c.envelopeLengthSeconds<=0)c.envelopeLengthSeconds=audioDragOriginal.offsetSeconds+audioDragOriginal.lengthSeconds;
        }else {audioDragLength=juce::jmax(minimum,snapPosition(c.lengthSeconds+delta));
            if(audioDragMode==4){operationMessage=juce::String::fromUTF8("Étirement audio : ")+juce::String(audioDragLength,2)+" s";repaint();return;}
            if(c.envelopeLengthSeconds<=0)c.envelopeLengthSeconds=c.offsetSeconds+c.lengthSeconds;c.lengthSeconds=audioDragLength;
        }
    }
    if(audioDragMode==2||audioDragMode==3){
        for(auto& clip:clips)if(clip.id==audioDragOriginal.id){
            const double from=(clip.startSeconds-audioDragOriginal.startSeconds)/audioDragOriginal.lengthSeconds;
            const double to=from+clip.lengthSeconds/audioDragOriginal.lengthSeconds;
            clip.gainAutomation=audioDragOriginal.gainAutomation;clip.panAutomation=audioDragOriginal.panAutomation;
            if(!AudioEngine::cropClipAutomation(clip.gainAutomation,from,to)||!AudioEngine::cropClipAutomation(clip.panAutomation,from,to))return;
        }
    }
    if(owner.audioEngine.replaceArrangementAudioClips(audioDragTrack,clips)){
        // A fade edits envelope metadata only; no waveform peak cache needs rebuilding.
        if(audioDragMode==8||audioDragMode==9||audioDragMode==10||audioDragMode==11){owner.repaint();repaint();}
        else refreshAudio(audioDragTrack);
    }
}

bool runArrangementTests(){
    const auto directory=juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("Liberty-arrangement-test-"+juce::Uuid().toString());
    struct Cleanup {juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{directory};
    auto require=[](bool ok,const char* label){if(!ok)throw std::runtime_error(label);};
    try {
        directory.createDirectory();
        LibertyClipNames names;names.ensure("a","piano");
        require(names.display("a","Piano")=="Piano","single clip name");
        names.ensure("b","piano");require(names.display("a","Piano")=="Piano 01"&&names.display("b","Piano")=="Piano 02","numbered clip names");
        require(names.rename("a",juce::String::fromUTF8("Mélodie d’été")),"manual clip name");
        require(names.display("a","Autre")==juce::String::fromUTF8("Mélodie d’été")&&names.display("b","Autre")=="Autre 02","track rename and manual override");
        juce::XmlElement namingXml("Project");names.save(namingXml);LibertyClipNames restoredNames;restoredNames.load(namingXml);
        restoredNames.ensure("c","piano");require(restoredNames.display("c","Piano")=="Piano 03","serial after save and deletion");
        require(restoredNames.display("a","Autre")==juce::String::fromUTF8("Mélodie d’été"),"accented name persistence");
        restoredNames.ensure("copy","guitar");require(restoredNames.display("copy","Guitare")=="Guitare","destination serial");
        for(int i=4;i<=100;++i)restoredNames.ensure("n"+juce::String(i),"piano");
        require(restoredNames.display("n100","Piano")=="Piano 100","serial beyond 99");
        auto source=std::make_shared<juce::AudioBuffer<float>>(1,48000);
        for(int i=0;i<48000;++i)source->setSample(0,i,.2f*std::sin(i*.07f));
        AudioClip c;c.id="original";c.sourceName=juce::String::fromUTF8("Échantillon original");c.sourceBuffer=source;c.sourceSampleRate=48000;c.lengthSeconds=1;
        c.clipGain=.7f;c.reverse=true;c.fadeInSeconds=.02;c.fadeOutSeconds=.05;
        require(owner.audioEngine.replaceArrangementAudioClips(0,{c}),"seed audio");
        {
            AudioEngine panEngine;
            auto neutral=c;neutral.reverse=false;neutral.fadeInSeconds=neutral.fadeOutSeconds=0.;
            neutral.clipGain=1.f;
            const auto centred=panEngine.renderArrangementAudioClip(neutral);
            require(centred!=nullptr,"pan centred render");
            auto left=neutral;left.clipPan=-1.f;
            const auto l=panEngine.renderArrangementAudioClip(left);
            auto right=neutral;right.clipPan=1.f;
            const auto r=panEngine.renderArrangementAudioClip(right);
            require(l&&r,"pan stereo renders");
            double signal=0.,error=0.,leak=0.;
            for(int i=0;i<centred->getNumSamples();++i){
                signal+=std::abs(centred->getSample(0,i));
                error+=std::abs(l->getSample(0,i)-centred->getSample(0,i))+std::abs(r->getSample(1,i)-centred->getSample(1,i));
                leak+=std::abs(l->getSample(1,i))+std::abs(r->getSample(0,i));
            }
            require(signal>1.&&error<1.e-5&&leak<1.e-5,"pan hard left right acoustic parity");
            auto envelope=std::make_shared<AudioEngine::ClipAutomationCurve>();
            envelope->relative=false;envelope->points={{0.,0.f,0},{1.,1.f,0}};
            require(AudioEngine::validClipAutomation(*envelope,false),"automation valid envelope");
            require(std::abs(AudioEngine::evaluateClipAutomation(*envelope,.5)-.5f)<1.e-6,"automation linear midpoint");
            envelope->points.front().shape=1;
            require(std::abs(AudioEngine::evaluateClipAutomation(*envelope,.5)-.25f)<1.e-6,"automation exponential midpoint");
            envelope->points.front().shape=2;
            require(std::abs(AudioEngine::evaluateClipAutomation(*envelope,.25)-.15625f)<1.e-6,"automation S quarter");
            envelope->points.front().shape=3;
            require(AudioEngine::validClipAutomation(*envelope,false)&&std::abs(AudioEngine::evaluateClipAutomation(*envelope,.5)-(float)(std::expm1(2.)/std::expm1(4.)))<1.e-6,"automation true exponential");
            envelope->points.front().shape=4;
            require(AudioEngine::validClipAutomation(*envelope,false)&&AudioEngine::evaluateClipAutomation(*envelope,.5)>.5f,"automation logarithmic midpoint");
            require(AudioEngine::evaluateClipAutomation(*envelope,0.)==0.f&&AudioEngine::evaluateClipAutomation(*envelope,1.)==1.f,"automation exact endpoints");
            for(int shape=0;shape<=5;++shape){
                auto original=std::make_shared<AudioEngine::ClipAutomationCurve>();original->relative=false;
                original->points={{0.,.2f,shape},{.6,1.f,shape},{1.,.4f,0}};
                original->points.front().handle1=.05;original->points.front().handle2=.7;
                AudioEngine::ClipAutomationPtr l=original,r=original,trim=original;
                require(AudioEngine::cropClipAutomation(l,0.,.37)&&AudioEngine::cropClipAutomation(r,.37,1.)&&AudioEngine::cropClipAutomation(trim,-.2,1.3),"automation crop");
                require(AudioEngine::validClipAutomation(*l,false)&&AudioEngine::validClipAutomation(*r,false)&&AudioEngine::validClipAutomation(*trim,false),"automation cropped validation");
                for(int i=0;i<=100;++i){const double t=i/100.;
                    require(std::abs(AudioEngine::evaluateClipAutomation(*l,t)-AudioEngine::evaluateClipAutomation(*original,.37*t))<2.e-6,"automation left shape parity");
                    require(std::abs(AudioEngine::evaluateClipAutomation(*r,t)-AudioEngine::evaluateClipAutomation(*original,.37+.63*t))<2.e-6,"automation right shape parity");
                    require(std::abs(AudioEngine::evaluateClipAutomation(*trim,t)-AudioEngine::evaluateClipAutomation(*original,-.2+1.5*t))<2.e-6,"automation extension shape parity");
                }
                if(shape==5){
                    auto normalized=*r;for(auto& p:normalized.points)AudioEngine::normalizeBezierSegment(p);
                    require(AudioEngine::validClipAutomation(normalized,false),"normalized Bezier valid");
                    for(int i=0;i<=100;++i)require(std::abs(AudioEngine::evaluateClipAutomation(normalized,i/100.)-AudioEngine::evaluateClipAutomation(*r,i/100.))<2.e-6,"normalized Bezier exact shape");
                }
                auto saved=neutral;saved.gainAutomation=r;juce::XmlElement x("Clip");AudioEngine::writeAudioClipProperties(x,saved);
                const auto restored=AudioEngine::readAudioClipProperties(x);
                require(restored.gainAutomation&&std::abs(AudioEngine::evaluateClipAutomation(*restored.gainAutomation,.25)-AudioEngine::evaluateClipAutomation(*r,.25))<2.e-6,"automation crop XML");
            }
            envelope->points.front().shape=0;
            auto automated=neutral;automated.gainAutomation=envelope;
            const auto rendered=panEngine.renderArrangementAudioClip(automated);
            require(rendered!=nullptr,"automation gain render");
            double automationError=0.;
            for(int i=0;i<rendered->getNumSamples();++i)
                automationError+=std::abs(rendered->getSample(0,i)-centred->getSample(0,i)*(float)(i/48000.));
            require(automationError<.01,"automation sample accurate gain");
            auto balance=std::make_shared<AudioEngine::ClipAutomationCurve>();
            balance->relative=false;balance->points={{0.,-1.f,0},{1.,1.f,0}};
            automated.panAutomation=balance;
            juce::XmlElement automationXml("Clip");AudioEngine::writeAudioClipProperties(automationXml,automated);
            const auto recovered=AudioEngine::readAudioClipProperties(automationXml);
            require(recovered.gainAutomation&&recovered.panAutomation&&recovered.panAutomation->points.back().value==1.f,"automation XML roundtrip");
            require(!AudioEngine::readAudioClipProperties(juce::XmlElement("Clip")).gainAutomation,"automation legacy default");
            require(applyClipAutomation({{0,c.id}},{envelope,balance},{true,true}),"automation transaction");
            require(owner.audioEngine.getArrangementAudioClips(0).front().gainAutomation!=nullptr,"automation primary publish");
            require(undoArrangement(false)&&!owner.audioEngine.getArrangementAudioClips(0).front().gainAutomation,"automation undo");
            require(undoArrangement(true)&&owner.audioEngine.getArrangementAudioClips(0).front().panAutomation!=nullptr,"automation redo");
            require(undoArrangement(false),"automation restore fixture");
            juce::XmlElement xml("Clip");AudioEngine::writeAudioClipProperties(xml,left);
            require(AudioEngine::readAudioClipProperties(xml).clipPan==-1.f,"pan XML roundtrip");
            xml.removeAttribute("clipPan");
            require(AudioEngine::readAudioClipProperties(xml).clipPan==0.f,"pan legacy default centre");
            auto invalid=neutral;invalid.clipPan=1.1f;
            require(!AudioEngine::validAudioClip(invalid),"pan invalid metadata");
            AudioClipEditPanel panel(neutral,[](const AudioClip&){return true;});
            panel.setPanForTest(-35.);
            require(panel.controlsWithinBoundsForTest()&&std::abs(panel.values().clipPan+.35f)<1.e-6,"pan editor binding");
            require(panEngine.replaceArrangementAudioClips(0,{left}),"pan primary publish");
            require(panEngine.getArrangementAudioClips(0).front().clipPan==-1.f,"pan primary metadata");
            panEngine.setTrackPan(0,.5f);
            juce::AudioBuffer<float> combined(2,2048);
            require(panEngine.renderOfflineForTesting(combined,48000,128),"pan mixconsole render");
            double level=0.,other=0.;
            for(int i=0;i<2048;++i){level+=std::abs(combined.getSample(0,i));other+=std::abs(combined.getSample(1,i));}
            require(level>1.&&other<1.e-5&&panEngine.getTrackPan(0)==.5f,"pan independent track balance");
        }

        // The clip editor is a real JUCE window with non-destructive controls.
        // Reading controls and cancelling must not touch the audio engine.
        int audioApplyCallbacks=0;
        AudioClip proposedAudio=c;
        AudioClipEditPanel cancelledAudio(c,[&](const AudioClip& v){
            ++audioApplyCallbacks;proposedAudio=v;return true;
        });
        require(cancelledAudio.getWidth()==560&&cancelledAudio.getHeight()==495
            &&cancelledAudio.controlsWithinBoundsForTest()
            &&std::abs(cancelledAudio.values().clipGain-c.clipGain)<.00001f
            &&cancelledAudio.values().reverse
            &&cancelledAudio.clickCancelForTest()
            &&audioApplyCallbacks==0,
            "audio editor blue JUCE window has accessible controls and cancel is inert");
        AudioClipEditPanel audioEditor(c,[&](const AudioClip& v){
            ++audioApplyCallbacks;proposedAudio=v;return true;
        });
        audioEditor.setValuesForTest(45,-7,.125,.205,false,true);
        const auto preparedAudio=audioEditor.values();
        require(audioEditor.controlsWithinBoundsForTest(),
            "audio editor all controls fit the panel after initialisation");
        require(std::abs(preparedAudio.clipGain-.45f)<.0001f,
            "audio editor gain slider updates prepared clip");
        require(std::abs(preparedAudio.pitchSemitones+7.0)<.00001,
            "audio editor pitch slider updates prepared clip");
        require(std::abs(preparedAudio.fadeInSeconds-.125)<.00001,
            "audio editor fade-in slider updates prepared clip");
        require(std::abs(preparedAudio.fadeOutSeconds-.205)<.00001,
            "audio editor fade-out slider updates prepared clip");
        require(!preparedAudio.reverse && preparedAudio.muted,
            "audio editor reverse and mute controls update prepared clip");
        require(std::abs(owner.audioEngine.getArrangementAudioClips(0)[0].clipGain-.7f)<.00001f
            &&audioApplyCallbacks==0,
            "audio editor does not affect engine until Apply");
        require(audioEditor.clickApplyForTest()&&audioApplyCallbacks==1,
            "real audio editor APPLY button dispatches precisely once");
        require(applyAudioClipEdit(0,c.id,proposedAudio),
            "non-destructive editor applies settings to selected audio clip");
        const auto afterAudioEditor=owner.audioEngine.getArrangementAudioClips(0);
        require(afterAudioEditor.size()==1,
            "audio edit retains exactly one independent primary region");
        require(afterAudioEditor[0].sourceBuffer==source
            &&afterAudioEditor[0].id==c.id
            &&afterAudioEditor[0].sourceName==c.sourceName,
            "audio edit retains source media and original identity");
        require(afterAudioEditor[0].startSeconds==c.startSeconds
            &&afterAudioEditor[0].offsetSeconds==c.offsetSeconds,
            "audio edit never changes clip placement or source offset");
        if(std::abs(afterAudioEditor[0].pitchSemitones+7.0)>.0001)
            throw std::runtime_error(
                ("audio clip pitch engine expected -7, received "
                 +juce::String(afterAudioEditor[0].pitchSemitones,8)).toStdString());
        require(std::abs(afterAudioEditor[0].clipGain-.45f)<.0001f,
            "audio edit transfers clip gain to playback engine");
        require(std::abs(afterAudioEditor[0].fadeInSeconds-.125)<.00001,
            "audio edit transfers fade-in to playback engine");
        require(std::abs(afterAudioEditor[0].fadeOutSeconds-.205)<.00001,
            "audio edit transfers fade-out to playback engine");
        require(!afterAudioEditor[0].reverse&&afterAudioEditor[0].muted,
            "audio edit transfers reverse and mute to playback engine");
        require(!applyAudioClipEdit(0,c.id,proposedAudio)
            &&!applyAudioClipEdit(-1,c.id,proposedAudio)
            &&!applyAudioClipEdit(0,"missing-clip",proposedAudio),
            "duplicate or invalid clip edit cannot create a new edit");
        require(undoArrangement(false),
            "audio clip edit shares the existing Arrangement Undo history");
        const auto undoneAudio=owner.audioEngine.getArrangementAudioClips(0);
        require(undoneAudio.size()==1
            &&undoneAudio[0].sourceBuffer==source
            &&undoneAudio[0].clipGain==c.clipGain
            &&undoneAudio[0].pitchSemitones==c.pitchSemitones
            &&undoneAudio[0].reverse==c.reverse
            &&undoneAudio[0].muted==c.muted
            &&undoneAudio[0].fadeInSeconds==c.fadeInSeconds
            &&undoneAudio[0].fadeOutSeconds==c.fadeOutSeconds,
            "Undo restores all original audio clip settings atomically");
        require(undoArrangement(true),
            "audio clip editor Redo restores the edited settings");
        const auto redoneAudio=owner.audioEngine.getArrangementAudioClips(0);
        require(std::abs(redoneAudio[0].pitchSemitones+7.0)<.0001
            &&redoneAudio[0].muted&&redoneAudio[0].sourceBuffer==source,
            "Redo preserves the source buffer and edited pitch/mute");
        require(undoArrangement(false),"restore audio fixture after editor tests");
        // An impossible value or a fade outside the clip is rejected before
        // any engine state or Undo history is changed.
        auto invalidAudio=c;invalidAudio.pitchSemitones=49;
        require(!applyAudioClipEdit(0,c.id,invalidAudio),
            "clip editor rejects transpositions outside the audio engine range");
        invalidAudio=c;invalidAudio.fadeOutSeconds=2;
        require(!applyAudioClipEdit(0,c.id,invalidAudio),
            "clip editor rejects a fade beyond the region duration");
        invalidAudio=c;invalidAudio.clipGain=-1.0f;
        require(!applyAudioClipEdit(0,c.id,invalidAudio),
            "clip editor rejects a negative gain before touching media");
        require(owner.audioEngine.getArrangementAudioClips(0)[0].clipGain==c.clipGain
            &&owner.audioEngine.getArrangementAudioClips(0)[0].sourceBuffer==source,
            "invalid audio edits never damage the original buffer");
        clearArrangementHistory();
        // Independent changes made while the editor is open must survive.
        auto concurrent=c;concurrent.muted=true;
        require(applyAudioClipEdit(0,c.id,concurrent),"concurrent mute");
        auto requested=c;requested.clipGain=.5f;
        require(applyAudioClipEdit(0,c.id,requested,&c),"merge independent editor change");
        auto merged=owner.audioEngine.getArrangementAudioClips(0);
        require(merged[0].muted&&merged[0].clipGain==.5f&&merged[0].sourceBuffer==source,
            "stale editor preserves independent changes and source");
        auto conflict=c;conflict.clipGain=.2f;
        require(!applyAudioClipEdit(0,c.id,conflict,&c),"reject conflicting gain edit");
        require(owner.audioEngine.getArrangementAudioClips(0)[0].clipGain==.5f,
            "conflict does not overwrite current gain");
        require(undoArrangement(false)&&undoArrangement(false),"undo merged and concurrent edits");
        require(owner.audioEngine.getArrangementAudioClips(0)[0].clipGain==c.clipGain&&
            !owner.audioEngine.getArrangementAudioClips(0)[0].muted,"restore original after merge test");
        clearArrangementHistory();

        const double px=getLibertyTimelinePixelsPerSecond();
        auto point=[&](int track,double seconds){return juce::Point<int>(owner.trackHeaderWidth+(int)std::lround(seconds*px),owner.getArrangeTrackTop(track)+34);};
        // Option-drag: mouseDown must be non-destructive. Create one duplicate
        // on the first actual drag, then move that duplicate; Undo/Redo
        // treats the whole gesture as one arrangement transaction.
        const auto duplicateBounds=audioBounds(0,c);
        if(px>40.0 && duplicateBounds.getWidth()>2*resizeZone+14){
            const auto centre=duplicateBounds.getCentre();
            activeArrangeTool=0;
            beginArrangementEdit();
            require(handleAudioDown(centre,true)&&audioDragMode==12
                    &&audioDuplicateId.isEmpty(),
                    "Option-click on clip body arms duplication without touching media");
            require(owner.audioEngine.getArrangementAudioClips(0).size()==1,
                    "Option-click alone never inserts a clip");
            dragAudio(centre.translated(2,0));
            require(owner.audioEngine.getArrangementAudioClips(0).size()==1
                    &&audioDuplicateId.isEmpty(),
                    "tiny Option movement stays below copy gesture threshold");
            audioDragTrack=-1;audioDragMode=0;audioDuplicateId.clear();
            finishArrangementEdit();
            require(owner.audioEngine.getArrangementAudioClips(0).size()==1,
                    "Option gesture without movement creates no duplicate");
            // The original already belongs to the selection, so this also
            // guards the group-move branch against stealing Option-drags.
            selectedAudio.clear();selectedAudio.insert({0,c.id});
            beginArrangementEdit();
            require(handleAudioDown(centre,true)&&audioDragMode==12
                    &&!movingGroup,
                    "Option on selected audio clip does not start group move");
            const int firstDrag=juce::jmax(10,(int)std::lround(px*.7));
            dragAudio(centre.translated(firstDrag,0));
            auto duplicateClips=owner.audioEngine.getArrangementAudioClips(0);
            require(duplicateClips.size()==2&&!audioDuplicateId.isEmpty()
                &&audioDuplicateId!=c.id,
                "Option drag inserts exactly one independent region");
            const auto copyId=audioDuplicateId;
            auto locate=[&](const std::vector<AudioClip>& clips,
                            const juce::String& id)->const AudioClip*{
                const auto it=std::find_if(clips.begin(),clips.end(),
                    [&id](const AudioClip& clip){return clip.id==id;});
                return it==clips.end()?nullptr:&*it;
            };
            const auto* original=locate(duplicateClips,c.id);
            const auto* duplicate=locate(duplicateClips,copyId);
            require(original&&duplicate&&original->startSeconds==c.startSeconds
                &&original->sourceBuffer==source
                &&duplicate->sourceBuffer==source
                &&duplicate->sourceSampleRate==c.sourceSampleRate
                &&duplicate->reverse==c.reverse
                &&duplicate->muted==c.muted
                &&duplicate->clipGain==c.clipGain
                &&duplicate->pitchSemitones==c.pitchSemitones
                &&duplicate->offsetSeconds==c.offsetSeconds
                &&duplicate->fadeInSeconds==c.fadeInSeconds
                &&duplicate->fadeOutSeconds==c.fadeOutSeconds
                &&duplicate->lengthSeconds==c.lengthSeconds,
                "Option drag preserves original clip and all non-destructive metadata");
            require(selectedAudio.size()==1
                &&selectedAudio.count({0,copyId})==1,
                "Option drag selects duplicate rather than the source");
            const auto secondDrag=juce::jmax(firstDrag+10,
                                        (int)std::lround(px*1.6));
            dragAudio(centre.translated(secondDrag,0));
            duplicateClips=owner.audioEngine.getArrangementAudioClips(0);
            duplicate=locate(duplicateClips,copyId);
            require(duplicateClips.size()==2
                &&duplicate&&duplicate->startSeconds
                    ==snapPosition(c.startSeconds+secondDrag/px)
                &&duplicate->sourceBuffer==source
                &&locate(duplicateClips,c.id)->startSeconds==c.startSeconds,
                "moving Option drag updates one clone with musical SNAP");
            audioDragTrack=-1;audioDragMode=0;audioDuplicateId.clear();
            finishArrangementEdit();
            require(undoArrangement(false)
                &&owner.audioEngine.getArrangementAudioClips(0).size()==1,
                "undo Option-drag removes only duplicate and restores original");
            require(undoArrangement(true)
                &&owner.audioEngine.getArrangementAudioClips(0).size()==2,
                "redo Option-drag restores the same duplicate and audio buffer");
            const auto redoneClips=owner.audioEngine.getArrangementAudioClips(0);
            const auto* redoneCopy=locate(redoneClips,copyId);
            require(redoneCopy&&redoneCopy->sourceBuffer==source
                &&redoneCopy->fadeInSeconds==c.fadeInSeconds
                &&redoneCopy->reverse==c.reverse,
                "redo restores duplication properties without rendering audio");
            require(undoArrangement(false)
                &&owner.audioEngine.getArrangementAudioClips(0).size()==1,
                "restore original clip after duplicated-audio test");
            selectedAudio.clear();clearArrangementHistory();
            // Option at a trim edge or fade grip must keep the normal
            // editing gestures rather than accidentally duplicating audio.
            beginArrangementEdit();
            const auto edge=juce::Point<int>{
                duplicateBounds.getX()+1,duplicateBounds.getCentreY()};
            require(handleAudioDown(edge,true)&&audioDragMode!=12,
                "Option near audio trim edge keeps its existing tool");
            audioDragTrack=-1;audioDragMode=0;audioDuplicateId.clear();
            finishArrangementEdit();
            require(owner.audioEngine.getArrangementAudioClips(0).size()==1,
                "Option near trim edge does not create a duplicate");
            selectedAudio.clear();clearArrangementHistory();
        }
        // Exercise the same fade grips used by the arrangement mouse path.
        // This also verifies a complete Undo/Redo roundtrip of fade metadata.
        const auto fadeBox=audioBounds(0,c);
        // Larger on-screen targets must be usable near the golden centre.
        if(px>20.0 && fadeBox.getWidth()>60 && fadeBox.getHeight()>32){
            const int handleX=fadeBox.getX()+(int)std::lround(fadeBox.getWidth()*c.fadeInSeconds/c.lengthSeconds);
            require(audioFadeHandleAt({handleX+8,fadeBox.getY()+24})==8,
                "larger manual fade grab region");
            require(audioFadeHandleAt({handleX,fadeBox.getY()+24+12})==8,
                "fade grip vertical hit boundary");
            require(audioFadeHandleAt({handleX,fadeBox.getY()+24+13})==0,
                "fade grip rejects clicks outside vertical boundary");
        }
        if(px>20.0 && fadeBox.getWidth()>60 && fadeBox.getHeight()>32){
            // Exercise two almost overlapping handles through the actual hit tester.
            auto closeClips=owner.audioEngine.getArrangementAudioClips(0);
            if(!closeClips.empty()){
                const auto originalCloseClip=closeClips.front();
                closeClips.front().fadeInSeconds=closeClips.front().lengthSeconds*0.5;
                closeClips.front().fadeOutSeconds=closeClips.front().lengthSeconds*0.5;
                if(owner.audioEngine.replaceArrangementAudioClips(0,closeClips)){
                    const auto closeBox=audioBounds(0,closeClips.front());
                    const int midX=closeBox.getX()+closeBox.getWidth()/2;
                    require(audioFadeHandleAt({midX,closeBox.getY()+19})==8,
                            "overlapping fade upper grip");
                    require(audioFadeHandleAt({midX,closeBox.getY()+29})==9,
                            "overlapping fade lower grip");
                    closeClips.front()=originalCloseClip;
                    require(owner.audioEngine.replaceArrangementAudioClips(0,closeClips),
                            "restore audio fade overlap test clip");
                }
            }
            const int dx=juce::jmax(2,(int)std::lround(.12*px));
            const juce::Point<int> fadeInPoint{
                fadeBox.getX()+(int)std::lround(fadeBox.getWidth()*c.fadeInSeconds/c.lengthSeconds),fadeBox.getY()+24};
            activeArrangeTool=0;
            require(audioFadeHandleAt(fadeInPoint)==8,"fade in grip hit");
            beginArrangementEdit();
            require(handleAudioDown(fadeInPoint)&&audioDragMode==8,"fade in mouse routing");
            dragAudio(fadeInPoint.translated(dx,0));
            audioDragTrack=-1;audioDragMode=0;finishArrangementEdit();
            const auto changed=owner.audioEngine.getArrangementAudioClips(0).front();
            require(std::abs(changed.fadeInSeconds-(c.fadeInSeconds+(double)dx/px))<.00001,
                    "fade in drag duration");
            require(changed.sourceBuffer==source&&changed.fadeOutSeconds==c.fadeOutSeconds
                    && changed.clipGain==c.clipGain&&changed.reverse==c.reverse,
                    "fade drag must retain audio properties");
            undoArrangement(false);
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds-c.fadeInSeconds)<.00001,
                    "undo fade");
            undoArrangement(true);
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds-changed.fadeInSeconds)<.00001,
                    "redo fade");
            undoArrangement(false); // Restore the starting clip for the remaining tests.
            // Independent fade curves must survive clip replacement and history.
            {
                auto curveClips=owner.audioEngine.getArrangementAudioClips(0);
                require(!curveClips.empty(),"fade curve test clip exists");
                beginArrangementEdit();
                curveClips.front().fadeInCurve=1;
                curveClips.front().fadeOutCurve=2;
                require(owner.audioEngine.replaceArrangementAudioClips(0,curveClips),
                        "apply independent fade curves");
                finishArrangementEdit();
                const auto applied=owner.audioEngine.getArrangementAudioClips(0).front();
                require(applied.fadeInCurve==1 && applied.fadeOutCurve==2,
                        "independent fade curves retained by audio engine");
                undoArrangement(false);
                const auto undone=owner.audioEngine.getArrangementAudioClips(0).front();
                require(undone.fadeInCurve==c.fadeInCurve && undone.fadeOutCurve==c.fadeOutCurve,
                        "undo independent fade curves");
                undoArrangement(true);
                const auto redone=owner.audioEngine.getArrangementAudioClips(0).front();
                require(redone.fadeInCurve==1 && redone.fadeOutCurve==2,
                        "redo independent fade curves");
                undoArrangement(false);
                juce::XmlElement fadeXml("Audio");
                AudioEngine::writeAudioClipProperties(fadeXml,redone);
                const auto restored=AudioEngine::readAudioClipProperties(fadeXml);
                require(restored.fadeInCurve==1 && restored.fadeOutCurve==2,
                        "manual fade curves project XML roundtrip");
                juce::XmlElement legacyFadeXml("Audio");
                const auto legacy=AudioEngine::readAudioClipProperties(legacyFadeXml);
                require(legacy.fadeInCurve==0 && legacy.fadeOutCurve==0,
                        "legacy projects default to linear fades");
            }
            // Shift must scale only the fade movement, preserving Undo/Redo.
            beginArrangementEdit();
            require(handleAudioDown(fadeInPoint)&&audioDragMode==8,
                    "fine fade mouse routing");
            dragAudio(fadeInPoint.translated(dx,0),true);
            audioDragTrack=-1;audioDragMode=0;finishArrangementEdit();
            const auto fineFade=owner.audioEngine.getArrangementAudioClips(0).front();
            require(std::abs(fineFade.fadeInSeconds-
                    (c.fadeInSeconds+0.2*(double)dx/px))<.00001,
                    "Shift fade fine adjustment");
            undoArrangement(false);
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds-
                    c.fadeInSeconds)<.00001,"undo fine fade");
            undoArrangement(true);
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds-
                    fineFade.fadeInSeconds)<.00001,"redo fine fade");
            undoArrangement(false);
            const juce::Point<int> fadeOutPoint{
                fadeBox.getRight()-(int)std::lround(fadeBox.getWidth()*c.fadeOutSeconds/c.lengthSeconds),fadeBox.getY()+24};
            require(audioFadeHandleAt(fadeOutPoint)==9,"fade out grip hit");
            beginArrangementEdit();
            require(handleAudioDown(fadeOutPoint)&&audioDragMode==9,"fade out mouse routing");
            dragAudio(fadeOutPoint.translated(-dx,0));
            audioDragTrack=-1;audioDragMode=0;finishArrangementEdit();
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeOutSeconds
                             -(c.fadeOutSeconds+(double)dx/px))<.00001,"fade out drag duration");
            undoArrangement(false);
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().fadeOutSeconds-c.fadeOutSeconds)<.00001,
                    "undo fade out");
        }

        // The real arrangement drag must update only the crossfade duration.
        if(px>40 && audioBounds(0,c).getHeight()>=43){
            AudioClip neighbour=c;neighbour.id="fade-neighbour";neighbour.startSeconds=.5;
            require(owner.audioEngine.replaceArrangementAudioClips(0,{c,neighbour}),"crossfade fixture");
            const auto original=owner.audioEngine.getArrangementAudioClips(0);
            const auto& secondClip=original[1];
            const int gripX=owner.trackHeaderWidth+(int)std::lround(secondClip.autoCrossfadeInEnd*px);
            const int gripY=audioBounds(0,secondClip).getBottom()-11;
            const juce::Point<int> grip{gripX,gripY};
            activeArrangeTool=0;
            require(crossfadeGripAt(grip).mode==11,"crossfade grip hit");
            beginArrangementEdit();
            require(handleAudioDown(grip)&&audioDragMode==11,"crossfade grip routing");
            const int dragPixels=juce::jmax(2,(int)std::round(.05*px));
            dragAudio(grip.translated(-dragPixels,0));
            audioDragTrack=-1;audioDragMode=0;finishArrangementEdit();
            const auto adjusted=owner.audioEngine.getArrangementAudioClips(0);
            const double wanted=.5-2.0*dragPixels/px;
            require(adjusted[1].startSeconds==.5 && adjusted[0].startSeconds==0,
                    "crossfade grip must not move clips");
            require(std::abs(adjusted[1].crossfadeDurationSeconds-wanted)<1.e-8,
                    "crossfade grip saved duration");
            require(undoArrangement(false),"crossfade undo command");
            require(owner.audioEngine.getArrangementAudioClips(0)[1].crossfadeDurationSeconds==0,
                    "crossfade undo restored automatic length");
            require(undoArrangement(true),"crossfade redo command");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0)[1].crossfadeDurationSeconds-wanted)<1.e-8,
                    "crossfade redo restored duration");
            // Exact 50 ms preset uses the same action as the context menu.
            require(applyProfessionalFadeChoice(0,neighbour.id,13,true,true),"professional crossfade preset");
            const auto preset=owner.audioEngine.getArrangementAudioClips(0);
            require(std::abs(preset[1].crossfadeDurationSeconds-.05)<1.e-9&&
                    preset[1].startSeconds==.5&&preset[0].startSeconds==0,
                    "professional crossfade duration and placement");
            require(!applyProfessionalFadeChoice(0,neighbour.id,17,true,true),
                    "professional oversized crossfade rejected");
            require(undoArrangement(false),"professional crossfade undo");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0)[1].crossfadeDurationSeconds-wanted)<1.e-8,
                    "professional crossfade undo duration");
            require(undoArrangement(true),"professional crossfade redo");
            require(applyProfessionalFadeChoice(0,neighbour.id,10,true,true),"professional automatic crossfade");
            require(owner.audioEngine.getArrangementAudioClips(0)[1].crossfadeDurationSeconds==0,
                    "professional automatic preference");
            require(applyProfessionalFadeChoice(0,neighbour.id,12,true,false),"professional manual fade preset");
            const auto manual=owner.audioEngine.getArrangementAudioClips(0);
            require(std::abs(manual[1].fadeInSeconds-.025)<1.e-9&&
                    manual[1].fadeOutSeconds==neighbour.fadeOutSeconds,
                    "professional independent manual fade");
            require(applyProfessionalFadeChoice(0,neighbour.id,105,true,false),"advanced manual sine");
            require(applyProfessionalFadeChoice(0,neighbour.id,130,false,false),"advanced custom outgoing");
            const auto advanced=owner.audioEngine.getArrangementAudioClips(0);
            require(advanced[1].fadeInCurve==5&&advanced[1].fadeOutCurve==30&&
                    advanced[0].fadeInCurve==c.fadeInCurve&&advanced[0].fadeOutCurve==c.fadeOutCurve,
                    "advanced independent curve selection");
            require(undoArrangement(false),"advanced custom undo");
            require(owner.audioEngine.getArrangementAudioClips(0)[1].fadeOutCurve==neighbour.fadeOutCurve,
                    "advanced custom undo restored");
            require(undoArrangement(true),"advanced custom redo");
            require(owner.audioEngine.getArrangementAudioClips(0)[1].fadeOutCurve==30,
                    "advanced custom redo restored");
            require(applyProfessionalFadeChoice(0,neighbour.id,10,true,false),"professional manual fade reset");
            require(owner.audioEngine.getArrangementAudioClips(0)[1].fadeInSeconds==0,
                    "professional manual fade reset duration");
            require(owner.audioEngine.replaceArrangementAudioClips(0,{c}),"crossfade fixture cleanup");
            clearArrangementHistory();
        }
        activeArrangeTool=4;beginArrangementEdit();handleAudioDown(point(0,.5));finishArrangementEdit();
        require(owner.audioEngine.getArrangementAudioClips(0).size()==2,"scissors route");
        undoArrangement(false);require(owner.audioEngine.getArrangementAudioClips(0).size()==1,"undo scissors");
        undoArrangement(true);require(owner.audioEngine.getArrangementAudioClips(0).size()==2,"redo scissors");
        activeArrangeTool=6;beginArrangementEdit();handleAudioDown(point(0,.75));finishArrangementEdit();
        auto regions=owner.audioEngine.getArrangementAudioClips(0);
        require(regions[1].muted&&!owner.audioEngine.isTrackMuted(0),"independent mute");
        activeArrangeTool=5;handleAudioDown(point(0,.75));beginArrangementEdit();handleAudioDown(point(1,2));finishArrangementEdit();
        require(owner.audioEngine.getArrangementAudioClips(1).size()==1,"audio paste");
        const auto pasted=owner.audioEngine.getArrangementAudioClips(1).front();
        require(pasted.sourceBuffer==source&&pasted.reverse&&pasted.muted&&pasted.clipGain==.7f&&pasted.offsetSeconds==.5,"paste properties");
        activeArrangeTool=2;beginArrangementEdit();handleAudioDown(point(2,0));finishArrangementEdit();
        const auto empty=owner.audioEngine.getArrangementAudioClips(2).front();
        require(empty.sourceBuffer&&empty.sourceBuffer->getMagnitude(0,empty.sourceBuffer->getNumSamples())==0,"empty audio region");
        require(owner.openAudioClipInDockAt(point(0,.75)),"dock extra region");
        require(owner.audioEngine.getAudioClipId(0)==regions[1].id&&!owner.dockMixerMode,"dock target");
        owner.audioEngine.setTrackClipGain(0,.3f);
        require(owner.audioEngine.getArrangementAudioClips(0)[1].clipGain==.7f,"dock isolation");
        clearArrangementHistory();
        Clip midi;midi.id=allocateClipId();midi.trackLane=0;midi.startSeconds=2;midi.lengthSeconds=1;midi.userLength=true;
        MidiEngine::NoteEvent note;note.startTick=120;note.lengthTicks=240;note.pitch=64;note.velocity=90;note.channel=1;midi.notes={note};midiClips.push_back(midi);
        owner.setSize(1600,3000);
        rectangleAnchor={owner.trackHeaderWidth,owner.getArrangeTop()};
        rectangleEnd={owner.trackHeaderWidth+(int)(4*px),owner.getArrangeTrackTop(owner.getAudioTrackCount())+owner.getArrangeTrackHeight(owner.getAudioTrackCount())};
        updateRectangleSelection();require(selectedClipIds.count(midi.id)&&selectedAudio.size()>=3,"mixed rectangle");
        const auto originalMidiStart=midiClips.front().startSeconds;
        const auto originalAudioStart=owner.audioEngine.getArrangementAudioClips(0).front().startSeconds;
        beginArrangementEdit();startGroup(originalMidiStart,0);moveSelectedGroup(1.25);finishArrangementEdit();
        require(midiClips.front().startSeconds==originalMidiStart+1.25&&owner.audioEngine.getArrangementAudioClips(0).front().startSeconds==originalAudioStart+1.25,"mixed move");
        undoArrangement(false);require(midiClips.front().startSeconds==originalMidiStart,"undo mixed move");
        updateRectangleSelection();
        beginArrangementEdit();eraseArrangementSelection();finishArrangementEdit();
        require(midiClips.empty()&&owner.audioEngine.getArrangementAudioClips(0).empty(),"mixed erase");
        undoArrangement(false);require(midiClips.size()==1&&owner.audioEngine.getArrangementAudioClips(0).size()==2,"mixed undo");
        // Real mixed audio/MIDI selection, single undo per collective operation.
        const auto groupAudio=owner.audioEngine.getArrangementAudioClips(0);
        const auto groupMidi=midiClips.front();
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(6),"mixed transpose");
        require(owner.audioEngine.getArrangementAudioClips(0).front().pitchSemitones==groupAudio.front().pitchSemitones+1&&
                midiClips.front().notes[0].pitch==groupMidi.notes[0].pitch+1,"mixed transpose playback properties");
        require(undoArrangement(false),"undo mixed transpose");
        require(midiClips.front().notes[0].pitch==groupMidi.notes[0].pitch&&
            owner.audioEngine.getArrangementAudioClips(0).front().sourceBuffer==source,"transpose undo preserves media");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(1),"align mixed starts");
        require(std::abs(midiClips.front().startSeconds-owner.audioEngine.getArrangementAudioClips(0).front().startSeconds)<1.e-9,"mixed starts aligned");
        require(undoArrangement(false),"undo mixed alignment");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(5),"collective audio gain");
        require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipGain-groupAudio.front().clipGain*.70794578f)<.00001f&&
            midiClips.front().notes[0].velocity==groupMidi.notes[0].velocity,"gain applies only to audio");
        require(undoArrangement(false),"undo group gain");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(!applyGroupClipOperation(8),"reject vertical group at upper boundary");
        require(applyGroupClipOperation(10),"duplicate mixed group");
        require(midiClips.size()==2&&owner.audioEngine.getArrangementAudioClips(0).size()==3&&
            selectedAudio.size()==1&&selectedClipIds.size()==1,"duplicate selects only copies");
        require(undoArrangement(false)&&midiClips.size()==1&&owner.audioEngine.getArrangementAudioClips(0).size()==2,"undo duplicate");
        require(undoArrangement(true)&&midiClips.size()==2,"redo duplicate");
        require(undoArrangement(false),"restore duplicate fixture");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(14,.01),"collective fade in");
        require(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds==.01,"fade in value");
        require(undoArrangement(false),"undo collective fade");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(16,2),"custom transpose");
        require(midiClips.front().notes[0].pitch==groupMidi.notes[0].pitch+2,"custom MIDI pitch");
        require(undoArrangement(false),"undo custom transpose");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(24,-6),"absolute audio gain");
        require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipGain-std::pow(10.,-.3))<1.e-6,"absolute gain value");
        require(undoArrangement(false),"undo absolute gain");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(applyGroupClipOperation(27,.015),"paired collective fades");
        require(owner.audioEngine.getArrangementAudioClips(0).front().fadeInSeconds==.015&&
            owner.audioEngine.getArrangementAudioClips(0).front().fadeOutSeconds==.015,"paired fade values");
        require(undoArrangement(false),"undo paired fades");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(!applyGroupClipOperation(27,86400),"reject oversized paired fades");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        const bool wasMuted=owner.audioEngine.getArrangementAudioClips(0).front().muted;
        require(applyGroupClipOperation(wasMuted?31:30),"collective mute state");
        require(owner.audioEngine.getArrangementAudioClips(0).front().muted!=wasMuted,"collective mute value");
        require(undoArrangement(false),"undo collective mute");
        require(owner.audioEngine.getArrangementAudioClips(0).front().muted==wasMuted,"restore mute value");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(!applyGroupClipOperation(24,13),"reject absolute gain overflow");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        const auto splitStart=groupAudio.front().startSeconds,splitLength=groupAudio.front().lengthSeconds;
        require(splitSelectedAudioAt(splitStart+splitLength*.5),"collective playhead split");
        require(owner.audioEngine.getArrangementAudioClips(0).size()==groupAudio.size()+1,"collective split count");
        require(undoArrangement(false),"undo collective split");
        require(owner.audioEngine.getArrangementAudioClips(0).size()==groupAudio.size(),"collective split restored");
        selectedAudio={{0,groupAudio.front().id}};selectAudioOnSelectedTracks();
        require(selectedAudio.size()==groupAudio.size(),"select all audio on chosen lane");
        // Metadata-only stress tests: the synthetic IDs intentionally have no
        // live media; this measures indexing/filtering/XML, not audio playback.
        {
            require(permanentGroups.empty(),"group stress fixture starts empty");
            for(int count:{100,500,1000}){
                const auto start=std::chrono::steady_clock::now();
                for(int n=0;n<count;++n){
                    PermanentClipGroup g;g.name="Stress "+juce::String(n);g.colour=n%32;g.locked=(n%2==0);
                    g.members.insert("audio:stress-"+juce::String(n));
                    g.members.insert("midi:"+juce::String(100000+n));
                    permanentGroups.emplace("stress-"+juce::String(n),std::move(g));
                }
                rebuildGroupIndex();
                require(matchingPermanentGroups("Stress",-1).size()==(size_t)count&&memberGroups.size()==(size_t)count*2,"group stress index");
                require(matchingPermanentGroups("Stress",31).size()==(size_t)(count/32),"group stress colour filter");
                juce::XmlElement xml("Project");savePermanentGroups(xml);
                const auto serialised=xml.toString();
                const auto loaded=juce::XmlDocument::parse(serialised);
                require(loaded!=nullptr,"group stress XML parse");loadPermanentGroups(*loaded);
                require(permanentGroups.size()==(size_t)count&&memberGroups.size()==(size_t)count*2,"group stress restore");
                require(permanentGroups.at("stress-31").colour==31&&permanentGroups.at("stress-0").locked,"group stress metadata fidelity");
                const double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                std::fprintf(stderr,"group_manager_metadata,%d,%.3f,%d\n",count,elapsed,(int)serialised.getNumBytesAsUTF8());
                permanentGroups.clear();rebuildGroupIndex();
            }
        }
        // Hierarchy metadata fixture: cycles, inherited lock and XML restoration.
        {
            PermanentClipGroup parent,child,grandchild;
            parent.name="Parent";parent.members={"audio:p1","audio:p2"};
            child.name="Child";child.parent="p";child.members={"audio:c1","audio:c2"};
            grandchild.name="Grandchild";grandchild.parent="c";grandchild.members={"audio:g1","audio:g2"};
            permanentGroups={{"p",parent},{"c",child},{"g",grandchild}};rebuildGroupIndex();
            require(groupRoot("g")=="p"&&hierarchicalMembers({"p"}).size()==6,"hierarchy closure");
            require(!validGroupParent("p","g")&&!validGroupParent("c","c")&&!validGroupParent("g","missing"),"hierarchy cycle rejection");
            permanentGroups.at("p").locked=true;require(lockedMember("audio:g1")&&subtreeLocked("c"),"hierarchy inherited lock");
            juce::XmlElement xml("Project");savePermanentGroups(xml);loadPermanentGroups(xml);
            require(groupRoot("g")=="p"&&lockedMember("audio:g2"),"hierarchy XML roundtrip");
            permanentGroups.at("p").parent="g";repairGroupParents();
            require(groupRoot("p").isNotEmpty()&&groupRoot("g").isNotEmpty(),"hierarchy corrupt cycle repair");
            permanentGroups.clear();rebuildGroupIndex();
        }
        // Permanent mixed groups: explicit membership, lock, persistence and Undo.
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(editPermanentGroup(54,juce::String::fromUTF8("Groupe témoin"),3),"create permanent group");
        const auto groupId=groupFor(audioGroupKey(groupAudio.front().id));
        require(groupId.isNotEmpty()&&groupFor(midiGroupKey(groupMidi.id))==groupId,"mixed group membership");
        selectedClipIds.clear();expandPermanentSelection();
        require(selectedClipIds.count(groupMidi.id)==1,"permanent mixed selection");
        require(editPermanentGroup(55,juce::String::fromUTF8("Groupe témoin"),31),"group expanded palette");
        require(matchingPermanentGroups("Groupe",31).size()==1&&matchingPermanentGroups("absent",-1).empty(),"group name and colour filter");
        require(selectPermanentIds({groupId})&&selectedClipIds.count(groupMidi.id),"manager select mixed group");
        {PermanentGroupManager manager(this);require(manager.layoutValid(),"group manager layout");}
        require(editPermanentGroup(55,juce::String::fromUTF8("Groupe témoin"),3),"restore original palette");
        {
            const auto initialGain=owner.audioEngine.getArrangementAudioClips(0).front().clipGain;
            const auto initialNotes=midiClips.front().notes;
            require(!initialNotes.empty(),"control MIDI fixture");
            const auto initialPitch=initialNotes.front().pitch;
            require(selectPermanentIds({groupId})&&applyGroupClipOperation(37,-6.),"control absolute audio gain");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipGain-std::pow(10.,-.3))<1.e-5&&midiClips.front().notes.front().pitch==initialPitch,"control absolute isolated audio");
            require(applyGroupClipOperation(38,-6.),"control relative audio gain");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipGain-std::pow(10.,-.6))<1.e-5,"control relative gain");
            const auto audioPitch=owner.audioEngine.getArrangementAudioClips(0).front().pitchSemitones;
            const int delta=initialPitch<127?1:-1;
            require(applyGroupClipOperation(39,delta),"control MIDI only transpose");
            require(midiClips.front().notes.front().pitch==initialPitch&&midiClips.front().transposeSemitones==delta&&playbackNotes(midiClips.front()).front().pitch==(int)initialPitch+delta&&owner.audioEngine.getArrangementAudioClips(0).front().pitchSemitones==audioPitch,"control MIDI isolated nondestructive transpose");
            juce::XmlElement midiProject("Project");saveProjectClips(midiProject);
            const auto* dynamic=midiProject.getChildByName("DynamicMidiClips");
            bool foundTranspose=false;for(auto* node=dynamic->getFirstChildElement();node;node=node->getNextElement())
                if(node->getIntAttribute("id")==midiClips.front().id)foundTranspose=node->getIntAttribute("transposeSemitones")==delta;
            require(foundTranspose,"control MIDI transpose XML");
            require(!applyGroupClipOperation(37,13.)&&!applyGroupClipOperation(39,.5),"control invalid input");
            require(undoArrangement(false)&&undoArrangement(false)&&undoArrangement(false),"control undo chain");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipGain-initialGain)<1.e-6&&midiClips.front().notes.front().pitch==initialPitch&&midiClips.front().transposeSemitones==0,"control restored baseline");
            require(selectPermanentIds({groupId}),"control restore selection");
            const auto beforePan=owner.audioEngine.getArrangementAudioClips(0).front().clipPan;
            require(applyGroupClipOperation(40,-75.),"pan group absolute");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipPan+.75f)<1.e-6,"pan absolute value");
            require(applyGroupClipOperation(41,100.),"pan group relative");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipPan-.25f)<1.e-6,"pan relative value");
            require(!applyGroupClipOperation(40,101.),"pan invalid value");
            require(undoArrangement(false)&&undoArrangement(false),"pan undo chain");
            require(std::abs(owner.audioEngine.getArrangementAudioClips(0).front().clipPan-beforePan)<1.e-6,"pan undo baseline");
            require(selectPermanentIds({groupId}),"pan restore selection");
        }
        {
            auto macros=permanentGroups.at(groupId).macros;auto& m=macros[0];
            m.name=juce::String::fromUTF8("Équilibre");m.colour=6;m.gain=m.pan=true;
            m.gainMin=-12.;m.gainMax=0.;m.panMin=-100.;m.panMax=100.;m.invertPan=true;m.value=.25;
            const auto baseline=owner.audioEngine.getArrangementAudioClips(0).front();
            GroupMacroPanel panel(macros,[](const GroupMacros&){return true;});require(panel.layoutValid(),"macro panel layout");
            panel.storeForTest(false);panel.setMacroForTest(0,.75);panel.storeForTest(true);panel.morphForTest(.5);
            const auto snapshot=panel.macrosForTest();require(snapshot[0].stateA==.25&&snapshot[0].stateB==.75&&snapshot[0].value==.5,"macro morph midpoint");
            m.stateA=.25;m.stateB=.75;
            m.midiChannel=2;m.midiCC=74;m.midiRelative=true;
            auto response=m;response.response=1;
            require(std::abs(response.responseValue(false)-.0625)<1.e-9,"macro quadratic response");
            std::uint64_t word=0;
            GroupMacroPanel midiPanel(macros,[](const GroupMacros&){return true;},{},{},[]()->std::uint64_t{return 0;},
                [&word](int ch,int cc,int)->std::uint64_t{return ch==2&&cc==74?word:0;});
            require(!midiPanel.assignCCForTest(1,2,74),"macro MIDI duplicate refusal");
            word=AudioEngine::advanceGroupMacroCCWord(word,1);
            word=AudioEngine::advanceGroupMacroCCWord(word,2);
            word=AudioEngine::advanceGroupMacroCCWord(word,127);
            midiPanel.pollMidiForTest();
            require(std::abs(midiPanel.macrosForTest()[0].value-(.25+2./127.))<1.e-9,"macro accumulated relative CC");
            auto sign=AudioEngine::advanceGroupMacroCCWord(0,3,1);
            sign=AudioEngine::advanceGroupMacroCCWord(sign,65,1);
            require(std::abs(groupMacroMidiValue(m,sign,0)-(.25+2./127.))<1.e-9,"macro sign magnitude relative");
            auto other=PermanentClipGroup{};other.container=true;other.name="MIDI conflict fixture";other.macros[0]=m;
            const auto otherId=juce::Uuid().toString();permanentGroups.emplace(otherId,other);rebuildGroupIndex();
            require(!groupMacroCCAvailable(groupId,2,74)&&!applyGroupMacros(groupId,macros),"macro project global conflict");
            permanentGroups.erase(otherId);rebuildGroupIndex();
            auto midiConflict=macros;midiConflict[1].midiChannel=2;midiConflict[1].midiCC=74;
            require(!applyGroupMacros(groupId,midiConflict),"macro persisted MIDI conflict");
            const auto beforePreview=captureArrangement().signature;
            require(applyGroupMacros(groupId,macros,true)&&captureArrangement().signature==beforePreview,"macro preview nonpersistent");
            owner.audioEngine.setGroupMacroPreview({});
            require(applyGroupMacros(groupId,macros),"macro multi target apply");
            auto actual=owner.audioEngine.getArrangementAudioClips(0).front();
            require(std::abs(actual.clipGain-std::pow(10.,-9./20.))<1.e-6&&std::abs(actual.clipPan-.5f)<1.e-6,"macro audio targets");
            auto conflict=macros;conflict[0].value=.6;conflict[1].gain=true;
            require(!applyGroupMacros(groupId,conflict),"macro conflicting target refusal");
            auto invalid=macros;invalid[0].gainMin=13.;require(!applyGroupMacros(groupId,invalid),"macro invalid range");
            juce::XmlElement xml("Project");savePermanentGroups(xml);loadPermanentGroups(xml);
            const auto& restored=permanentGroups.at(groupId).macros[0];
            require(restored.name==m.name&&restored.colour==6&&restored.invertPan&&restored.value==.25&&restored.stateA==.25&&restored.stateB==.75&&restored.gain&&restored.pan&&restored.midiChannel==2&&restored.midiCC==74&&restored.midiRelative,"macro XML roundtrip");
            require(undoArrangement(false),"macro undo");
            actual=owner.audioEngine.getArrangementAudioClips(0).front();
            require(actual.clipGain==baseline.clipGain&&actual.clipPan==baseline.clipPan&&permanentGroups.at(groupId).macros[0].isDefault(),"macro undo exact");
            require(undoArrangement(true)&&permanentGroups.at(groupId).macros[0].gain,"macro redo");
            require(groupMacroMidiRoutes.size()==1,"macro permanent route rebuilt");
            const auto key=128+74;
            const auto prior=groupMacroMidiRoutes.at(key).last;
            const auto moved=AudioEngine::advanceGroupMacroCCWord(prior,8);
            pollPermanentGroupMacroMidi([&](int ch,int cc,int)->std::uint64_t{return ch==2&&cc==74?moved:0;});
            const auto actualValue=permanentGroups.at(groupId).macros[0].value;
            require(std::abs(actualValue-(.25+8./127.))<1.e-9,"macro permanent MIDI without panel");
            actual=owner.audioEngine.getArrangementAudioClips(0).front();
            require(std::abs(actual.clipGain-std::pow(10.,(-12.+12.*actualValue)/20.))<1.e-6,"macro permanent audio target");
            require(undoArrangement(false)&&undoArrangement(false)&&selectPermanentIds({groupId}),"macro fixture restore");
        }
        require(applyGroupClipOperation(35)&&midiClips.front().muted&&owner.audioEngine.getArrangementAudioClips(0).front().muted,"group mixed mute");
        require(undoArrangement(false),"undo group mixed mute");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(editPermanentGroup(56)&&selectionLocked()&&!applyGroupClipOperation(5),"group lock collective edit");
        require(undoArrangement(false),"undo group lock");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds.clear();expandPermanentSelection();
        require(!selectionLocked()&&selectedClipIds.count(groupMidi.id),"unlock restored");
        require(applyGroupClipOperation(10),"duplicate permanent group");
        require(permanentGroups.size()==2&&selectedPermanentGroups().size()==1&&
            *selectedPermanentGroups().begin()!=groupId,"duplicate gets independent group");
        require(undoArrangement(false)&&permanentGroups.size()==1,"undo duplicate permanent group");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        groupingSuspended=true;selectedClipIds.clear();expandPermanentSelection();
        require(selectedClipIds.empty(),"suspended group selection");
        groupingSuspended=false;expandPermanentSelection();
        require(selectedClipIds.count(groupMidi.id),"resume permanent group selection");
        juce::XmlElement groupXml("Project");savePermanentGroups(groupXml);loadPermanentGroups(groupXml);
        require(permanentGroups.at(groupId).colour==3&&permanentGroups.at(groupId).name==juce::String::fromUTF8("Groupe témoin"),"group XML roundtrip");
        require(editPermanentGroup(57)&&permanentGroups.empty(),"dissolve group");
        require(undoArrangement(false)&&permanentGroups.count(groupId),"undo dissolve");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(editPermanentGroup(57),"cleanup group");
        // Naming uses the actual clip identities, without changing notes or media.
        syncClipNames();const auto audioKey="audio:"+owner.audioEngine.getArrangementAudioClips(0).front().id;
        const auto midiKey="midi:"+juce::String(midiClips.front().id);
        const auto namingBefore=clipNames.entries.at(audioKey).number;
        setLibertyTrackName(0,"Guitare");require(clipNames.display(audioKey,trackClipName(0)).startsWith("Guitare "),"live track name");
        setLibertyTrackName(0,juce::String::fromUTF8("Guitare électrique"));require(clipNames.display(audioKey,trackClipName(0)).startsWith(juce::String::fromUTF8("Guitare électrique ")),"live accented track rename");
        beginArrangementEdit();require(clipNames.rename(audioKey,juce::String::fromUTF8("Prise préférée")),"rename audio");finishArrangementEdit();
        undoArrangement(false);require(clipNames.entries.at(audioKey).manual.isEmpty(),"undo name");
        undoArrangement(true);require(clipNames.entries.at(audioKey).manual==juce::String::fromUTF8("Prise préférée"),"redo name");
        require(clipNames.rename(midiKey,juce::String::fromUTF8("Thème principal")),"rename MIDI");
        const auto named=namedClips();for(const auto& namedClip:named)if(namedClip.key==audioKey){
            require(nameKeyAt(nameBounds(namedClip).getCentre())==audioKey,"title hit area");
            require(nameKeyAt({namedClip.bounds.getCentreX(),namedClip.bounds.getBottom()-5}).isEmpty(),"body editor hit area");
        }
        // Exercise the real project writer, relative media paths and reader.
        const auto project=directory.getChildFile("Régions.liberty");
        selectedAudio={{0,groupAudio.front().id}};selectedClipIds={groupMidi.id};
        require(editPermanentGroup(54,juce::String::fromUTF8("Groupe portable"),2),"group project seed");
        const auto portableGroup=groupFor(audioGroupKey(groupAudio.front().id));
        require(owner.saveProjectToFile(project),"save project");
        const auto saved=owner.audioEngine.getArrangementAudioClips(0);
        const auto moved=directory.getChildFile("Déplacé");moved.createDirectory();
        require(project.copyFileTo(moved.getChildFile(project.getFileName())),"portable project copy");
        const auto media=directory.getChildFile("Régions_Media");
        require(media.copyDirectoryTo(moved.getChildFile(media.getFileName()))&&media.moveFileTo(directory.getChildFile("Médias originaux")),"portable media copy");
        // Project v18 stores all native drum kits in a separate immutable
        // directory. Relocate the referenced kits and their samples as well
        // as the arrangement media; the source assets must not mask a
        // broken relative-path restore.
        const auto portableXml=juce::XmlDocument::parse(project);
        require(portableXml!=nullptr,"portable project XML");
        std::set<juce::String> relocatedKitDirs;
        for(const auto* node:portableXml->getChildIterator())
        {
            if(!node->hasTagName("DrumSampler"))continue;
            const auto relative=node->getStringAttribute("kitFile");
            const auto kit=directory.getChildFile(relative);
            const auto kitDir=kit.getParentDirectory();
            require(relative.isNotEmpty()&&!juce::File::isAbsolutePath(relative)&&
                kitDir.getParentDirectory()==directory&&kitDir!=directory,
                "portable drum kit relative path");
            if(relocatedKitDirs.insert(kitDir.getFileName()).second)
            {
                const auto relocatedDir=moved.getChildFile(kitDir.getFileName());
                require(kit.existsAsFile()&&kitDir.copyDirectoryTo(relocatedDir)&&
                    kitDir.moveFileTo(directory.getChildFile("Original_"+kitDir.getFileName())),
                    "portable drum kit and sample directory copy");
            }
            require(moved.getChildFile(relative).existsAsFile(),"portable relocated drum kit");
        }
        require(!relocatedKitDirs.empty(),"portable drum kit fixture");
        require(owner.loadProjectFromFile(moved.getChildFile(project.getFileName())),"load relocated project");
        const auto loaded=owner.audioEngine.getArrangementAudioClips(0);
        require(loaded.size()==saved.size()&&loaded[0].id==saved[0].id&&loaded[0].muted==saved[0].muted
            &&loaded[0].offsetSeconds==saved[0].offsetSeconds&&loaded[0].clipGain==saved[0].clipGain,"project properties");
        require(loaded[0].sourceBuffer&&loaded[1].sourceBuffer,"project media");
        require(groupFor(audioGroupKey(loaded[0].id))==portableGroup&&groupFor(midiGroupKey(groupMidi.id))==portableGroup&&
            permanentGroups.at(portableGroup).name=="Groupe portable"&&permanentGroups.at(portableGroup).colour==2,
            "permanent group native project roundtrip");
        selectedAudio={{0,loaded[0].id}};selectedClipIds.clear();expandPermanentSelection();
        require(selectedClipIds.count(groupMidi.id),"restored permanent selection");
        require(editPermanentGroup(57),"dissolve restored group");
        for(int i=0;i<48000;++i)require(std::abs(loaded[0].sourceBuffer->getSample(0,i)-source->getSample(0,i))<.000001f,"saved media fidelity");
        require(midiClips.size()==1&&midiClips[0].notes[0].startTick==120,"project MIDI");
        require(clipNames.entries.at(audioKey).manual==juce::String::fromUTF8("Prise préférée")&&clipNames.entries.at(audioKey).number==namingBefore,"audio name project persistence");
        require(clipNames.entries.at(midiKey).manual==juce::String::fromUTF8("Thème principal"),"MIDI name project persistence");
        const auto lastSerial=clipNames.counters.at("audio:0");
        // This scenario deletes audio only. The group restoration test above
        // deliberately selected its MIDI member; do not carry that selection
        // into the unrelated audio deletion and subsequent MIDI paste test.
        selectedClipIds.clear();
        selectedAudio.clear();for(const auto& clip:loaded)selectedAudio.insert({0,clip.id});
        require(permanentGroups.empty()&&selectedClipIds.empty(),"audio-only deletion selection");
        eraseArrangementSelection();
        require(midiClips.size()==1&&midiClips[0].id==groupMidi.id&&midiClips[0].notes[0].startTick==120,
            "audio deletion preserves original MIDI clip");
        require(owner.saveProjectToFile(project)&&owner.loadProjectFromFile(project),"save deletion");
        require(owner.audioEngine.getArrangementAudioClips(0).empty(),"deleted media must not reappear");
        require(midiClips.size()==1&&midiClips[0].id==groupMidi.id&&midiClips[0].notes[0].startTick==120,
            "audio deletion project reload preserves original MIDI clip");
        activeArrangeTool=2;handleAudioDown(point(0,0));syncClipNames();
        const auto createdKey="audio:"+owner.audioEngine.getArrangementAudioClips(0).front().id;
        require(clipNames.entries.at(createdKey).number>lastSerial,"no serial recycling after project reload");
        activeArrangeTool=5;handleAudioDown(point(0,.5));handleAudioDown(point(0,20));syncClipNames();
        const auto copied=owner.audioEngine.getArrangementAudioClips(0).back();
        require(clipNames.entries.at("audio:"+copied.id).number>clipNames.entries.at(createdKey).number,"audio paste unique number");
        const int midiRow=owner.getAudioTrackCount();
        activeArrangeTool=5;applyClipTool(point(midiRow,2.5));applyClipTool(point(midiRow,6));syncClipNames();
        require(midiClips.size()==2,"MIDI paste route");
        const auto pastedMidiKey="midi:"+juce::String(midiClips.back().id);
        require(clipNames.entries.at(pastedMidiKey).manual.isEmpty()&&clipNames.entries.at(pastedMidiKey).number>clipNames.entries.at(midiKey).number,"MIDI copy receives automatic unique name");
        require(midiClips.back().notes[0].startTick==120&&midiClips.back().notes[0].lengthTicks==240,"naming preserves MIDI content");
        // Test direct in-place MIDI editing through the actual controller.
        owner.setArrangeTrackHeight(midiRow,120);setBounds(owner.getLocalBounds());
        midiClips.back().lengthSeconds=juce::jmax(3.0,midiClips.back().lengthSeconds);
        inlineMidiMode=true;activeArrangeTool=0;
        const int inlineIndex=(int)midiClips.size()-1;
        owner.setArrangeTrackHeight(midiRow,64);setBounds(owner.getLocalBounds());
        require(owner.getArrangeTrackHeight(midiRow)==38
            &&inlineMidiArea(midiClips[(size_t)inlineIndex],false).isEmpty(),
            "collapsed Arrangement track has no editable MIDI body");
        // Unlike the old silent no-op, selecting Edit MIDI must automatically
        // expose the note grid in a collapsed track.
        inlineMidiMode=false;
        inlineMidiClearSelection();activeArrangeTool=4;
        require(inlineMidiExecuteAction(3,
                midiClips[(size_t)inlineIndex].id,false)
            &&inlineMidiMode&&activeArrangeTool==0
            &&owner.getArrangeTrackHeight(midiRow)>=144
            &&!inlineMidiArea(midiClips[(size_t)inlineIndex],false).isEmpty(),
            "MIDI edit expands only the collapsed target track");
        setBounds(owner.getLocalBounds());
        const auto originalNote=midiClips[(size_t)inlineIndex].notes[0];
        const auto hitRect=inlineMidiNoteBounds(midiClips[(size_t)inlineIndex],false,originalNote);
        require(!hitRect.isEmpty(),"inline MIDI note bounds");
        const auto hitPoint=hitRect.getCentre();
        bool inlineInstrumentHit=false;int inlineHitClip=-1,inlineHitNote=-1;
        require(inlineMidiAt(hitPoint,inlineInstrumentHit,inlineHitClip,inlineHitNote)
            && !inlineInstrumentHit && inlineHitClip==inlineIndex && inlineHitNote==0,
            "inline MIDI note hit testing");
        beginArrangementEdit();
        require(inlineMidiDown(hitPoint,false)&&inlineMidiDragging,"inline MIDI note drag begins");
        const int noteDelta=juce::jmax(8,(int)std::lround(.30*getLibertyTimelinePixelsPerSecond()));
        inlineMidiDrag(hitPoint.translated(noteDelta,0));
        inlineMidiDragging=false;inlineMidiOriginalNotes.clear();inlineMidiNoteIndex=-1;
        finishArrangementEdit();
        const auto updatedNote=midiClips[(size_t)inlineIndex].notes[0];
        require(updatedNote.startTick!=originalNote.startTick,"inline MIDI note time edit");
        require(updatedNote.pitch==originalNote.pitch && updatedNote.lengthTicks==originalNote.lengthTicks
                && updatedNote.velocity==originalNote.velocity,"inline MIDI preserves note attributes");
        undoArrangement(false);
        require(midiClips[(size_t)inlineIndex].notes[0].startTick==originalNote.startTick,
                "inline MIDI undo");
        undoArrangement(true);
        require(midiClips[(size_t)inlineIndex].notes[0].startTick==updatedNote.startTick,
                "inline MIDI redo");
        // The grid must remain visible above the colour-filled MIDI region.
        // Draw at actual Arrangement coordinates: no synthetic Graphics
        // transform, which would otherwise alter the clip-region intersection.
        {
            const double pxNow=getLibertyTimelinePixelsPerSecond();
            const double barSeconds=secondsPerMeasure();
            if(std::isfinite(pxNow)&&pxNow>0 && std::isfinite(barSeconds)&&barSeconds>0){
                const double barCoordinate=owner.trackHeaderWidth+barSeconds*pxNow;
                // Work near the first bar if the current zoom is extremely wide.
                const int barX=(barCoordinate>0.0&&barCoordinate<5000.0)
                    ?(int)std::lround(barCoordinate):owner.trackHeaderWidth;
                const int pictureWidth=juce::jmax(800,barX+70);
                juce::Image gridCheck(juce::Image::ARGB,pictureWidth,120,true);
                {
                    // JUCE's native Direct2D image cannot be read while its
                    // Graphics context is alive. End the frame before readback.
                    juce::Graphics gridGraphics(gridCheck);
                    gridGraphics.fillAll(juce::Colour(0xff244d72));
                    const int x=juce::jmax(owner.trackHeaderWidth,barX-40);
                    drawMidiClipTimeGrid(gridGraphics,{x,10,80,80},true);
                }
                const auto on=gridCheck.getPixelAt(barX,47);
                const auto off=gridCheck.getPixelAt(barX+4,47);
                require(on!=off,"MIDI clip grid visible over clip fill");
            }
        }
        // Direct resize uses a separate right-edge gesture; dragging the note body
        // above already verified moving the note without changing its duration.
        const auto resizeBefore=midiClips[(size_t)inlineIndex].notes[0];
        const auto resizedClip=midiClips[(size_t)inlineIndex];
        const auto resizeRect=inlineMidiNoteBounds(resizedClip,false,resizeBefore)
            .getIntersection(inlineMidiArea(resizedClip,false));
        require(resizeRect.getWidth()>=3,"inline MIDI resize visible bounds");
        const juce::Point<int> resizePoint{resizeRect.getRight()-1,resizeRect.getCentreY()};
        require(inlineMidiResizeGripAt(resizedClip,false,resizeBefore,resizePoint),
                "inline MIDI right-edge grip hit");
        beginArrangementEdit();
        require(inlineMidiDown(resizePoint,false) && inlineMidiDragging && inlineMidiResizing,
                "inline MIDI starts note resize rather than move");
        // Extend by two beats so the later shrink is a real edit, not a
        // no-op at the default quarter-note SNAP minimum.
        const int growPixels=juce::jmax(8,(int)std::lround(1.0*getLibertyTimelinePixelsPerSecond()));
        inlineMidiDrag(resizePoint.translated(growPixels,0));
        inlineMidiDragging=false;inlineMidiResizing=false;
        inlineMidiOriginalNotes.clear();inlineMidiNoteIndex=-1;finishArrangementEdit();
        const auto grownNote=midiClips[(size_t)inlineIndex].notes[0];
        require(grownNote.lengthTicks>resizeBefore.lengthTicks,
                "inline MIDI resize extends duration");
        require(grownNote.startTick==resizeBefore.startTick
                && grownNote.pitch==resizeBefore.pitch
                && grownNote.velocity==resizeBefore.velocity
                && grownNote.channel==resizeBefore.channel
                && grownNote.muted==resizeBefore.muted
                && grownNote.probability==resizeBefore.probability,
                "inline MIDI resize preserves note properties");
        undoArrangement(false);
        require(midiClips[(size_t)inlineIndex].notes[0].lengthTicks==resizeBefore.lengthTicks,
                "inline MIDI resize undo");
        undoArrangement(true);
        require(midiClips[(size_t)inlineIndex].notes[0].lengthTicks==grownNote.lengthTicks,
                "inline MIDI resize redo");
        // Large negative/positive drags remain inside the clip, with a positive
        // note duration, and can be undone like other Arrangement changes.
        const auto shortenedClip=midiClips[(size_t)inlineIndex];
        const auto longBounds=inlineMidiNoteBounds(shortenedClip,false,grownNote)
            .getIntersection(inlineMidiArea(shortenedClip,false));
        const juce::Point<int> longGrip{longBounds.getRight()-1,longBounds.getCentreY()};
        beginArrangementEdit();
        require(inlineMidiDown(longGrip,false)&&inlineMidiResizing,"inline MIDI shrink grip");
        inlineMidiDrag(longGrip.translated(-100000,0));
        inlineMidiDragging=false;inlineMidiResizing=false;
        inlineMidiOriginalNotes.clear();inlineMidiNoteIndex=-1;finishArrangementEdit();
        const auto shortNote=midiClips[(size_t)inlineIndex].notes[0];
        require(shortNote.lengthTicks>0 && shortNote.startTick==grownNote.startTick,
                "inline MIDI minimum duration");
        require(shortNote.lengthTicks<grownNote.lengthTicks,
                "inline MIDI shrink changes note duration");
        undoArrangement(false);
        require(midiClips[(size_t)inlineIndex].notes[0].lengthTicks==grownNote.lengthTicks,
                "inline MIDI shrink undo");
        // Ensure the 8 legacy tools retain their same positions and override
        // direct note editing when another tool is active.
        for(int tool=0;tool<8;++tool){
            require(toolAt(toolBounds(tool).getCentre())==tool,"eight arrangement tools unchanged");
            activeArrangeTool=tool;
            if(tool!=0){
                bool otherIns=false;int otherClip=-1,otherNote=-1;
                require(!inlineMidiAt(resizePoint,otherIns,otherClip,otherNote),
                    "inline MIDI only responds to selection tool");
            }
        }
        activeArrangeTool=0;inlineMidiMode=false;
        // Preview MIDI phrases without activating editing in compact lanes.
        owner.setArrangeTrackHeight(midiRow,54);setBounds(owner.getLocalBounds());
        const auto previewClip=midiClips[(size_t)inlineIndex];
        require(inlineMidiArea(previewClip,false).isEmpty(),
                "compact lane must not enable full note editor");
        const auto mini=inlineMidiPreviewArea(previewClip,false);
        require(!mini.isEmpty() && mini.getHeight()>=5,
                "compact MIDI preview has a visible region");
        const auto miniNote=inlineMidiPreviewNoteBounds(previewClip,false,
            previewClip.notes.front()).getIntersection(mini);
        require(!miniNote.isEmpty(),"compact MIDI note preview is visible");
        bool previewIns=false;int previewIndex=-1,previewNote=-1;
        require(!inlineMidiAt(miniNote.getCentre(),previewIns,previewIndex,previewNote),
                "read-only MIDI preview does not enable edit hit testing");
        // Legacy fixed-scale painter must never appear beside the real clip.
        require(owner.midiClipOverlay.isRetired() && !owner.midiClipOverlay.isVisible(),
                "legacy MIDI overlay retired, timer stopped after modern controller takeover");
        {
            juce::Image legacy(juce::Image::ARGB, 1000, 180, true);
            {
                juce::Graphics graphics(legacy);
                owner.midiClipOverlay.paint(graphics);
            }
            // One readback after the frame, not one GPU map per pixel.
            const juce::Image::BitmapData pixels(legacy,juce::Image::BitmapData::readOnly);
            for(int y=0;y<legacy.getHeight();++y)
                for(int x=0;x<legacy.getWidth();++x)
                    require(pixels.getPixelColour(x,y).getAlpha()==0,
                            "retired MIDI overlay must paint no pixels");
        }
        const auto beforePreview=stateSignature();
        {
            juce::Image image(juce::Image::ARGB,juce::jmax(1,mini.getRight()+2),
                juce::jmax(1,mini.getBottom()+2),true);
            {
                juce::Graphics graphics(image);
                graphics.fillAll(juce::Colour(0xff091b30));
                drawInlineMidiNotes(graphics,false,previewClip);
            }
            require(image.getPixelAt(miniNote.getCentreX(),miniNote.getCentreY())
                    !=juce::Colour(0xff091b30),
                    "MIDI preview paints notes in normal mode");
        }
        require(stateSignature()==beforePreview,
                "rendering a MIDI preview must not change clip data");
        // Multi-select in the Arrangement: Shift-click toggles individual notes,
        // a Shift rectangle selects a group, and moving one selected note
        // preserves all offsets and attributes in the shared edit transaction.
        owner.setArrangeTrackHeight(midiRow,180);setBounds(owner.getLocalBounds());
        inlineMidiMode=true;activeArrangeTool=0;
        const int multiClip=(int)midiClips.size()-1;
        // Select the fixture first: selectClip syncs the previously active
        // Piano Roll state into its clip and must not overwrite our test notes.
        selectClip(false,multiClip);
        auto& phrase=midiClips[(size_t)multiClip];
        phrase.lengthSeconds=juce::jmax(4.0,phrase.lengthSeconds);
        MidiEngine::NoteEvent first=phrase.notes.front();
        first.startTick=240;first.lengthTicks=720;first.pitch=60;first.velocity=93;
        MidiEngine::NoteEvent second=first;
        second.pitch=64;second.velocity=71;second.channel=2;
        MidiEngine::NoteEvent third=first;
        third.startTick=1920;third.pitch=67;third.velocity=46;
        phrase.notes={first,second,third};
        require(owner.midiEngine.replaceNotes(phrase.notes),"MIDI multi-select fixture notes");
        syncPlayback();
        inlineMidiClearSelection();clearArrangementHistory();
        const auto& multiInitial=midiClips[(size_t)multiClip];
        const auto n1=inlineMidiNoteBounds(multiInitial,false,multiInitial.notes[0]).getCentre();
        const auto n2=inlineMidiNoteBounds(multiInitial,false,multiInitial.notes[1]).getCentre();
        require(inlineMidiDown(n1,false,true),"shift-select first MIDI note");
        require(inlineMidiDown(n2,false,true),"shift-select second MIDI note");
        require(inlineMidiSelectedNotes.size()==2 && inlineMidiSelectedNotes.count(0)
                && inlineMidiSelectedNotes.count(1),"additive MIDI selection");
        require(inlineMidiDown(n2,false,true) && inlineMidiSelectedNotes.size()==1,
                "shift-click deselects MIDI note");
        require(inlineMidiDown(n2,false,true) && inlineMidiSelectedNotes.size()==2,
                "shift-click reselects MIDI note");
        const auto beforeGroup=midiClips[(size_t)multiClip].notes;
        beginArrangementEdit();
        require(inlineMidiDown(n1,false) && inlineMidiDragging && !inlineMidiResizing,
                "drag selected note starts MIDI group move");
        require(inlineMidiDragSelection.size()==2,"two notes in drag snapshot");
        inlineMidiDrag(n1.translated(juce::jmax(8,(int)std::lround(
                           .5*getLibertyTimelinePixelsPerSecond())),-8));
        inlineMidiFinishGesture();finishArrangementEdit();
        const auto movedGroup=midiClips[(size_t)multiClip].notes;
        require(movedGroup.size()==3,"MIDI group keeps all notes");
        require(movedGroup[0].startTick!=beforeGroup[0].startTick
                && movedGroup[0].startTick-beforeGroup[0].startTick
                    ==movedGroup[1].startTick-beforeGroup[1].startTick,
                "MIDI group preserves note time offsets");
        require((int)movedGroup[0].pitch-(int)beforeGroup[0].pitch
                 ==(int)movedGroup[1].pitch-(int)beforeGroup[1].pitch,
                "MIDI group pitch intervals preserved");
        require(movedGroup[2].startTick==beforeGroup[2].startTick
                && movedGroup[2].pitch==beforeGroup[2].pitch,
                "unselected MIDI notes stay fixed");
        require(movedGroup[0].lengthTicks==beforeGroup[0].lengthTicks
                && movedGroup[1].lengthTicks==beforeGroup[1].lengthTicks
                && movedGroup[0].velocity==beforeGroup[0].velocity
                && movedGroup[1].velocity==beforeGroup[1].velocity
                && movedGroup[1].channel==beforeGroup[1].channel,
                "MIDI group preserves duration velocity and channel");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].startTick==beforeGroup[0].startTick
                && midiClips[(size_t)multiClip].notes[1].startTick==beforeGroup[1].startTick,
                "MIDI group undo");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].startTick==movedGroup[0].startTick
                && midiClips[(size_t)multiClip].notes[1].startTick==movedGroup[1].startTick,
                "MIDI group redo");
        // Group resize: drag the right edge of a selected note, preserving
        // the relative lengths, starts, pitch, velocity and channel.
        inlineMidiClearSelection();
        const auto beforeResizeGroup=midiClips[(size_t)multiClip].notes;
        const auto g1=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            beforeResizeGroup[0]).getCentre();
        const auto g2=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            beforeResizeGroup[1]).getCentre();
        require(inlineMidiDown(g1,false,true),"group resize select first");
        require(inlineMidiDown(g2,false,true),"group resize select second");
        require(inlineMidiSelectedNotes.size()==2,"group resize selection retained");
        const auto gripRect=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
                beforeResizeGroup[0])
            .getIntersection(inlineMidiArea(midiClips[(size_t)multiClip],false));
        const auto resizeGrip=juce::Point<int>(gripRect.getRight()-1,
                                                gripRect.getCentreY());
        require(inlineMidiResizeGripAt(midiClips[(size_t)multiClip],false,
                beforeResizeGroup[0],resizeGrip),"group resize grip geometry");
        beginArrangementEdit();
        require(inlineMidiDown(resizeGrip,false) && inlineMidiResizing
                && inlineMidiDragSelection.size()==2,
                "group resize retains both notes");
        const int extendPx=juce::jmax(8,(int)std::lround(
            0.5*getLibertyTimelinePixelsPerSecond()));
        inlineMidiDrag(resizeGrip.translated(extendPx,0));
        inlineMidiFinishGesture();finishArrangementEdit();
        const auto resizedGroup=midiClips[(size_t)multiClip].notes;
        require(resizedGroup.size()==beforeResizeGroup.size()
                && resizedGroup[0].lengthTicks>beforeResizeGroup[0].lengthTicks,
                "group resize extends note lengths");
        const auto groupLengthDelta=resizedGroup[0].lengthTicks
                                    -beforeResizeGroup[0].lengthTicks;
        require(resizedGroup[1].lengthTicks-beforeResizeGroup[1].lengthTicks
                ==groupLengthDelta,"group resize keeps relative lengths");
        require(resizedGroup[2].lengthTicks==beforeResizeGroup[2].lengthTicks
                && resizedGroup[2].startTick==beforeResizeGroup[2].startTick,
                "group resize never changes unselected notes");
        for(int k=0;k<2;++k){
            const auto& after=resizedGroup[(size_t)k];
            const auto& before=beforeResizeGroup[(size_t)k];
            require(after.startTick==before.startTick
                    && after.pitch==before.pitch
                    && after.velocity==before.velocity
                    && after.channel==before.channel
                    && after.muted==before.muted
                    && after.probability==before.probability,
                    "group resize keeps MIDI attributes");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].lengthTicks
                    ==beforeResizeGroup[0].lengthTicks
                && midiClips[(size_t)multiClip].notes[1].lengthTicks
                    ==beforeResizeGroup[1].lengthTicks,
                "group resize undo");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].lengthTicks
                    ==resizedGroup[0].lengthTicks
                && midiClips[(size_t)multiClip].notes[1].lengthTicks
                    ==resizedGroup[1].lengthTicks,
                "group resize redo");
        inlineMidiClearSelection();
        // Shrinking a group cannot pass the shortest minimum or clip end.
        const auto beforeShrink=midiClips[(size_t)multiClip].notes;
        const auto sh1=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            beforeShrink[0]).getCentre();
        const auto sh2=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            beforeShrink[1]).getCentre();
        require(inlineMidiDown(sh1,false,true)&&inlineMidiDown(sh2,false,true),
                "group shrink selection");
        const auto shrinkRect=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
                beforeShrink[0])
            .getIntersection(inlineMidiArea(midiClips[(size_t)multiClip],false));
        const auto shrinkGrip=juce::Point<int>(shrinkRect.getRight()-1,
                                                shrinkRect.getCentreY());
        beginArrangementEdit();
        require(inlineMidiDown(shrinkGrip,false)&&inlineMidiResizing
                && inlineMidiDragSelection.size()==2,"group shrink starts");
        inlineMidiDrag(shrinkGrip.translated(-100000,0));
        inlineMidiFinishGesture();finishArrangementEdit();
        const auto shortened=midiClips[(size_t)multiClip].notes;
        require(shortened[0].lengthTicks>0&&shortened[1].lengthTicks>0
                &&shortened[0].lengthTicks<beforeShrink[0].lengthTicks
                &&shortened[1].lengthTicks<beforeShrink[1].lengthTicks,
                "group shrink clamps to positive durations");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].lengthTicks
                    ==beforeShrink[0].lengthTicks
                && midiClips[(size_t)multiClip].notes[1].lengthTicks
                    ==beforeShrink[1].lengthTicks,
                "group shrink undo");
        // Option-drag copies multiple selected notes without moving sources.
        // The gesture spans a single Arrangement Undo transaction.
        inlineMidiClearSelection();
        const auto sourceNotes=midiClips[(size_t)multiClip].notes;
        const auto copyFirst=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            sourceNotes[0]).getCentre();
        const auto copySecond=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            sourceNotes[1]).getCentre();
        require(inlineMidiDown(copyFirst,false,true)
                &&inlineMidiDown(copySecond,false,true)
                &&inlineMidiSelectedNotes.size()==2,"duplicate selected MIDI notes");
        beginArrangementEdit();
        require(inlineMidiDown(copyFirst,true) && inlineMidiDragging
                && inlineMidiDuplicating && inlineMidiDragSelection.size()==2,
                "Option drag starts group duplication");
        require(midiClips[(size_t)multiClip].notes.size()==sourceNotes.size(),
                "Option down does not delete source notes");
        const int copyPixels=juce::jmax(8,(int)std::lround(
            0.5*getLibertyTimelinePixelsPerSecond()));
        inlineMidiDrag(copyFirst.translated(copyPixels,0));
        inlineMidiCompleteGesture();finishArrangementEdit();
        const auto copiedNotes=midiClips[(size_t)multiClip].notes;
        require(copiedNotes.size()==sourceNotes.size()+2,
                "Option drag creates exactly two new MIDI notes");
        const auto notesEqual=[](const MidiEngine::NoteEvent& a,
                                 const MidiEngine::NoteEvent& b){
            return a.startTick==b.startTick && a.lengthTicks==b.lengthTicks
                && a.pitch==b.pitch && a.velocity==b.velocity
                && a.channel==b.channel && a.muted==b.muted
                && a.probability==b.probability;
        };
        for(const auto& source:sourceNotes)
            require(std::any_of(copiedNotes.begin(),copiedNotes.end(),
                [&](const auto& note){return notesEqual(note,source);}),
                "Option drag keeps every original note unchanged");
        require(inlineMidiSelectedNotes.size()==2,
                "duplicated MIDI notes become the selected group");
        const auto copiedA=copiedNotes[(size_t)*inlineMidiSelectedNotes.begin()];
        const auto copiedB=copiedNotes[(size_t)*std::next(inlineMidiSelectedNotes.begin())];
        require(copiedA.startTick!=sourceNotes[0].startTick
                && copiedB.startTick!=sourceNotes[1].startTick,
                "copied MIDI group moves by a musical delta");
        require(copiedA.startTick-copiedB.startTick
                ==sourceNotes[0].startTick-sourceNotes[1].startTick,
                "copied MIDI group preserves source timing intervals");
        require(copiedA.lengthTicks==sourceNotes[0].lengthTicks
                &&copiedB.lengthTicks==sourceNotes[1].lengthTicks
                &&copiedA.velocity==sourceNotes[0].velocity
                &&copiedB.velocity==sourceNotes[1].velocity,
                "duplicate MIDI group preserves duration and velocity");
        undoArrangement(false);
        const auto restoredNotes=midiClips[(size_t)multiClip].notes;
        require(restoredNotes.size()==sourceNotes.size(),
                "Option drag Undo removes only the copies");
        for(size_t n=0;n<sourceNotes.size();++n)
            require(notesEqual(restoredNotes[n],sourceNotes[n]),
                "Option drag Undo restores exact original MIDI notes");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes.size()==copiedNotes.size(),
                "Option drag Redo restores MIDI copies");
        // Previous Option-click removal remains available, with no accidental
        // deletion on mouse-down: deletion occurs only on mouse-up.
        inlineMidiClearSelection();
        const auto beforeOptionClick=midiClips[(size_t)multiClip].notes;
        const auto clickPoint=inlineMidiNoteBounds(midiClips[(size_t)multiClip],false,
            beforeOptionClick[0]).getCentre();
        beginArrangementEdit();
        require(inlineMidiDown(clickPoint,true) &&inlineMidiDuplicating,
                "Option click begins a pending gesture");
        require(midiClips[(size_t)multiClip].notes.size()==beforeOptionClick.size(),
                "Option click must not delete on mouse-down");
        inlineMidiCompleteGesture();finishArrangementEdit();
        require(midiClips[(size_t)multiClip].notes.size()+1==beforeOptionClick.size(),
                "Option click still deletes exactly one MIDI note");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==beforeOptionClick.size(),
                "Option click delete can be undone");
        inlineMidiClearSelection();
        // Marquee in the note area uses Shift + drag from empty space.
        const auto activeArea=inlineMidiArea(midiClips[(size_t)multiClip],false);
        const auto emptyPoint=juce::Point<int>(activeArea.getX()+2,activeArea.getBottom()-2);
        require(inlineMidiDown(emptyPoint,false,true) && inlineMidiMarquee,
                "shift-drag starts MIDI note rectangle");
        inlineMidiMarqueeDrag(activeArea.getTopRight().translated(-1,1));
        inlineMidiFinishGesture();
        require(inlineMidiSelectedNotes.size()>=2,
                "MIDI marquee selects intersecting notes");
        // A change to another Arrangement tool must disable note hit testing.
        for(int tool=1;tool<8;++tool){
            activeArrangeTool=tool;
            bool ins=false;int ci=-1,ni=-1;
            require(!inlineMidiAt(n1,ins,ci,ni),
                    "eight existing Arrangement tools take precedence");
        }
        activeArrangeTool=0;
        // Keyboard nudge stays local to the selected MIDI notes and is
        // independently undoable, with the SNAP and all MIDI values intact.
        // Restore a three-note fixture: the duplication test above intentionally
        // creates coincident notes, which would make index-based assertions
        // ambiguous after the MIDI engine re-sorts equal-start copies.
        inlineMidiClearSelection();
        midiClips[(size_t)multiClip].notes={first,second,third};
        require(owner.midiEngine.replaceNotes(
            midiClips[(size_t)multiClip].notes),"keyboard nudge fixture notes");
        syncPlayback();clearArrangementHistory();
        const auto keyboardBefore=midiClips[(size_t)multiClip].notes;
        require(keyboardBefore.size()>=3,"nudge fixture has three notes");
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        require(inlineMidiNudgeSelected(juce::KeyPress::rightKey,false),
            "MIDI keyboard right nudge dispatched");
        const auto keyboardMoved=midiClips[(size_t)multiClip].notes;
        const auto snapSeconds=getLibertySnapSeconds(owner.tempoBpm);
        const auto stepTicks=snapSeconds>0?juce::jmax<std::int64_t>(1,
            MidiEngine::secondsToTick(snapSeconds,owner.tempoBpm))
            :MidiEngine::ticksPerQuarterNote/4;
        require(keyboardMoved[0].startTick-keyboardBefore[0].startTick==stepTicks
            && keyboardMoved[1].startTick-keyboardBefore[1].startTick==stepTicks,
            "MIDI keyboard respects horizontal snap");
        require(keyboardMoved[2].startTick==keyboardBefore[2].startTick
            && keyboardMoved[0].lengthTicks==keyboardBefore[0].lengthTicks
            && keyboardMoved[1].lengthTicks==keyboardBefore[1].lengthTicks
            && keyboardMoved[0].velocity==keyboardBefore[0].velocity
            && keyboardMoved[1].channel==keyboardBefore[1].channel,
            "MIDI nudge preserves other notes and properties");
        require(inlineMidiSelectedNotes.size()==2,
            "MIDI note selection follows the moved notes");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].startTick==keyboardBefore[0].startTick
            && midiClips[(size_t)multiClip].notes[1].startTick==keyboardBefore[1].startTick,
            "MIDI keyboard undo");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].startTick==keyboardMoved[0].startTick
            && midiClips[(size_t)multiClip].notes[1].startTick==keyboardMoved[1].startTick,
            "MIDI keyboard redo");
        // Undo/Redo clears the transient selection by design.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        require(inlineMidiNudgeSelected(juce::KeyPress::upKey,false),
            "MIDI up arrow dispatched");
        const auto keyboardPitched=midiClips[(size_t)multiClip].notes;
        require(keyboardPitched[0].pitch==keyboardMoved[0].pitch+1
            && keyboardPitched[1].pitch==keyboardMoved[1].pitch+1
            && keyboardPitched[2].pitch==keyboardMoved[2].pitch,
            "MIDI keyboard transposes selected notes by semitone");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].pitch==keyboardMoved[0].pitch,
            "MIDI pitch nudge undo");
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        const auto beforeOctave=midiClips[(size_t)multiClip].notes;
        require(inlineMidiNudgeSelected(juce::KeyPress::upKey,true),
            "Shift up arrow dispatched");
        const auto octave=midiClips[(size_t)multiClip].notes;
        require(octave[0].pitch==beforeOctave[0].pitch+12
            && octave[1].pitch==beforeOctave[1].pitch+12,
            "Shift up arrow transposes notes by octave");
        undoArrangement(false);
        // Velocity editing works on multi-selection without shifting note
        // start, pitch, duration or any other MIDI expression data.
        inlineMidiMode=true;inlineMidiVelocityMode=true;
        inlineMidiClearSelection();
        const auto beforeVelocity=midiClips[(size_t)multiClip].notes;
        require(beforeVelocity.size()==3,"velocity test fixture");
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        const auto velocityNoteBounds=inlineMidiNoteBounds(
            midiClips[(size_t)multiClip],false,beforeVelocity[0])
            .getIntersection(inlineMidiArea(midiClips[(size_t)multiClip],false));
        require(!velocityNoteBounds.isEmpty(),"velocity editing note visible");
        const auto velocityPoint=velocityNoteBounds.getCentre();
        beginArrangementEdit();
        require(inlineMidiDown(velocityPoint,false) && inlineMidiVelocityDragging
            && inlineMidiDragSelection.size()==2 && !inlineMidiResizing,
            "velocity drag captures selected notes");
        inlineMidiDrag(velocityPoint.translated(0,-20));
        inlineMidiCompleteGesture();finishArrangementEdit();
        const auto afterVelocity=midiClips[(size_t)multiClip].notes;
        require(afterVelocity.size()==beforeVelocity.size()
            && afterVelocity[0].velocity==beforeVelocity[0].velocity+10
            && afterVelocity[1].velocity==beforeVelocity[1].velocity+10
            && afterVelocity[2].velocity==beforeVelocity[2].velocity,
            "velocity drag applies shared offset only to selected notes");
        for(size_t k=0;k<beforeVelocity.size();++k){
            const auto& a=beforeVelocity[k];const auto& b=afterVelocity[k];
            require(a.startTick==b.startTick && a.lengthTicks==b.lengthTicks
                && a.pitch==b.pitch && a.channel==b.channel
                && a.muted==b.muted && a.probability==b.probability,
                "velocity changes preserve timing pitch channel and probability");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].velocity
                   ==beforeVelocity[0].velocity
            && midiClips[(size_t)multiClip].notes[1].velocity
                   ==beforeVelocity[1].velocity,
            "group velocity undo");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].velocity
                   ==afterVelocity[0].velocity,
            "group velocity redo");
        // Mouse drag clamp preserves the original relative difference even
        // when one note reaches MIDI velocity 127.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1};
        const auto beforeMax=midiClips[(size_t)multiClip].notes;
        const auto maxPoint=inlineMidiNoteBounds(
            midiClips[(size_t)multiClip],false,beforeMax[0]).getCentre();
        beginArrangementEdit();
        require(inlineMidiDown(maxPoint,false)&&inlineMidiVelocityDragging,
            "velocity saturation drag starts");
        inlineMidiDrag(maxPoint.translated(0,-500));
        inlineMidiCompleteGesture();finishArrangementEdit();
        const auto saturated=midiClips[(size_t)multiClip].notes;
        require(saturated[0].velocity<=127 && saturated[1].velocity<=127
            && (int)saturated[0].velocity-(int)saturated[1].velocity
              ==(int)beforeMax[0].velocity-(int)beforeMax[1].velocity,
            "velocity saturation maintains dynamic differences");
        undoArrangement(false);
        // Fixed velocity command is a single undoable edit; unselected
        // notes and the dock's independent controls are unchanged.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1};
        const auto beforeFixed=midiClips[(size_t)multiClip].notes;
        require(inlineMidiSetVelocitySelected(64),"set fixed velocity");
        const auto fixed=midiClips[(size_t)multiClip].notes;
        require(fixed[0].velocity==64 && fixed[1].velocity==64
            && fixed[2].velocity==beforeFixed[2].velocity,
            "fixed velocity changes selection only");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].velocity
                    ==beforeFixed[0].velocity
            && midiClips[(size_t)multiClip].notes[1].velocity
                    ==beforeFixed[1].velocity,
            "fixed velocity undo");
        // Real dialog dispatch: select all even after leaving the direct
        // editor for Scissors, then apply a fixed preset and undo it.
        const int panelClipId=midiClips[(size_t)multiClip].id;
        inlineMidiMode=false;inlineMidiVelocityMode=false;
        inlineMidiClearSelection();activeArrangeTool=4;
        require(inlineMidiExecuteAction(3,panelClipId,false)
            &&inlineMidiMode&&activeArrangeTool==0
            &&inlineMidiSelectedClipId==panelClipId
            &&inlineMidiSelectedNotes.size()==3,
            "MIDI window Select all activates direct editing and correct clip");
        require(inlineMidiExecuteAction(2,panelClipId,false)
            &&inlineMidiVelocityMode,
            "MIDI window velocity mode enables real Arrangement note editing");
        require(inlineMidiExecuteAction(2,panelClipId,false)
            &&!inlineMidiVelocityMode,
            "MIDI window velocity mode can be switched off");
        inlineMidiSelectedNotes={0,1};
        activeArrangeTool=5;
        const auto panelBefore=midiClips[(size_t)multiClip].notes;
        require(inlineMidiExecuteAction(1080,panelClipId,false)
            &&activeArrangeTool==0,
            "MIDI window switches from Glue to Selection before applying");
        const auto panelAfter=midiClips[(size_t)multiClip].notes;
        require(panelAfter[0].velocity==80&&panelAfter[1].velocity==80
            &&panelAfter[2].velocity==panelBefore[2].velocity,
            "MIDI window fixed velocity only changes selected notes");
        undoArrangement(false);
        for(size_t k=0;k<panelBefore.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].velocity
                ==panelBefore[k].velocity,
                "MIDI window preset Undo restores all note values");
        undoArrangement(true);
        for(size_t k=0;k<panelAfter.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].velocity
                ==panelAfter[k].velocity,
                "MIDI window preset Redo restores selected notes");
        undoArrangement(false);
        require(!inlineMidiExecuteAction(1064,panelClipId+123456,false),
            "MIDI window never applies a command to another clip");
        InlineMidiActionsPanel editorPanel(
            [](int){return true;},
            []()->InlineMidiActionsPanel::State{return {1,1,2,3};});
        require(editorPanel.isActionEnabled(3)
            &&editorPanel.isActionEnabled(8)
            &&editorPanel.isActionEnabled(12),
            "JUCE MIDI window enables presets and curves for multiple notes");
        InlineMidiActionsPanel emptyPanel(
            [](int){return false;},
            []()->InlineMidiActionsPanel::State{return {0,0,0,3};});
        require(emptyPanel.isActionEnabled(2)
            &&emptyPanel.isActionEnabled(3)
            &&emptyPanel.isActionEnabled(8),
            "JUCE window commands stay available without a previous note selection");

        // A compact real viewport must reveal the whole existing editor
        // through vertical scrolling, without duplicating or disabling JUCE
        // buttons at the bottom of the panel.
        int scrollActionCalls=0;
        auto* scrollingEditor=new InlineMidiActionsPanel(
            [&scrollActionCalls](int choice){
                ++scrollActionCalls;
                return choice==2502;
            },
            []()->InlineMidiActionsPanel::State{return {1,0,4,4};});
        InlineMidiActionsViewport scrollingDialog(scrollingEditor,560);
        require(scrollingDialog.getHeight()==560
            &&scrollingDialog.getWidth()==608
            &&scrollingDialog.getViewedComponent()==scrollingEditor,
            "MIDI editor viewport owns its original panel at a compact height");
        require(scrollingEditor->getHeight()==1420
            &&scrollingDialog.getViewPositionY()==0,
            "MIDI viewport initially shows the top of the unmodified editor");
        require(scrollingDialog.hasAccessibleBottomControlsForTest()
            &&scrollingDialog.getViewPositionY()>0,
            "MIDI viewport scroll reaches chord-strum and close controls");
        require(scrollingEditor->isActionEnabled(22)
            &&scrollingEditor->clickActionForTest(22)
            &&scrollActionCalls==1,
            "bottom MIDI strum button stays wired when the editor is scrolled");
        scrollingDialog.setViewPosition(0,0);
        require(scrollingDialog.getViewPositionY()==0
            &&scrollingEditor->isActionEnabled(3),
            "scrolling back restores access to upper velocity actions");
        auto* shortScreenEditor=new InlineMidiActionsPanel(
            [](int){return true;},
            []()->InlineMidiActionsPanel::State{return {0,0,0,4};});
        InlineMidiActionsViewport minimumDialog(shortScreenEditor,180);
        require(minimumDialog.getHeight()==360
            &&minimumDialog.hasAccessibleBottomControlsForTest(),
            "small-screen MIDI editor clamps height and keeps footer reachable");
        // Check real button callbacks, not only direct helper calls. Both
        // fixed velocity and crescendo must work from a fresh right-click
        // even when the previous clip tool was Mute or Glue.
        inlineMidiMode=false;inlineMidiVelocityMode=false;
        inlineMidiClearSelection();activeArrangeTool=6;
        const auto noSelectionBefore=midiClips[(size_t)multiClip].notes;
        InlineMidiActionsPanel wiredPanel(
            [this,panelClipId](int action){
                return inlineMidiExecuteAction(action,panelClipId,false);
            },
            [this,panelClipId]()->InlineMidiActionsPanel::State {
                const auto it=std::find_if(midiClips.begin(),midiClips.end(),
                    [panelClipId](const Clip& c){return c.id==panelClipId;});
                if(it==midiClips.end())return {0,0,0,0};
                const bool same=inlineMidiSelectedClipId==panelClipId
                    &&!inlineMidiSelectedInstrument;
                return {inlineMidiMode?1:0,
                        inlineMidiVelocityMode?1:0,
                        same?(int)inlineMidiSelectedNotes.size():0,
                        (int)it->notes.size()};
            });
        require(wiredPanel.isActionEnabled(5)
            &&wiredPanel.clickActionForTest(5),
            "real JUCE preset button handles a clip without selected notes");
        const auto noSelectionFixed=midiClips[(size_t)multiClip].notes;
        require(inlineMidiMode&&activeArrangeTool==0
            &&inlineMidiSelectedClipId==panelClipId
            &&inlineMidiSelectedNotes.size()==noSelectionBefore.size(),
            "preset button activates editing and selects the target clip");
        for(const auto& n:noSelectionFixed)
            require(n.velocity==80,
                "real fixed preset applies to all notes when selection was empty");
        undoArrangement(false);
        for(size_t k=0;k<noSelectionBefore.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].velocity
                ==noSelectionBefore[k].velocity,
                "real preset button edits are undoable");
        inlineMidiClearSelection();activeArrangeTool=5;
        require(wiredPanel.clickActionForTest(8),
            "real JUCE crescendo button dispatches without preselection");
        const auto noSelectionRamp=midiClips[(size_t)multiClip].notes;
        require(activeArrangeTool==0
            &&noSelectionRamp[0].velocity==64
            &&noSelectionRamp[1].velocity==64
            &&noSelectionRamp[2].velocity==100,
            "real crescendo applies to MIDI notes in musical time");
        undoArrangement(false);
        for(size_t k=0;k<noSelectionBefore.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].velocity
                ==noSelectionBefore[k].velocity,
                "JUCE crescendo button Undo restores every original velocity");

        // Use the real JUCE buttons to double selected MIDI notes by an
        // octave, preserving expression, original notes and Undo/Redo.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        const auto octaveBefore=midiClips[(size_t)multiClip].notes;
        require(wiredPanel.isActionEnabled(13)
            &&wiredPanel.clickActionForTest(13),
            "real JUCE octave-up button dispatches");
        const auto octaveUp=midiClips[(size_t)multiClip].notes;
        require(octaveUp.size()==octaveBefore.size()+2
            &&inlineMidiSelectedNotes.size()==2,
            "octave-up adds two selected copies and preserves the originals");
        for(int i=0;i<2;++i){
            const auto& source=octaveBefore[(size_t)i];
            bool originalFound=false,copyFound=false;
            for(int k=0;k<(int)octaveUp.size();++k){
                const auto& n=octaveUp[(size_t)k];
                if(n.startTick!=source.startTick || n.channel!=source.channel)
                    continue;
                if(n.pitch==source.pitch)originalFound=true;
                if((int)n.pitch==(int)source.pitch+12
                   &&n.lengthTicks==source.lengthTicks
                   &&n.velocity==source.velocity &&n.muted==source.muted
                   &&n.probability==source.probability){
                    copyFound=true;
                    require(inlineMidiSelectedNotes.count(k)!=0,
                        "octave-up selects the new notes after engine sorting");
                }
            }
            require(originalFound&&copyFound,
                "octave-up leaves the source and copies MIDI expression");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==octaveBefore.size(),
            "octave-up Undo restores the original chord");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes.size()==octaveUp.size(),
            "octave-up Redo restores both copies");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        require(wiredPanel.isActionEnabled(14)
            &&wiredPanel.clickActionForTest(14),
            "real JUCE octave-down button dispatches");
        const auto octaveDown=midiClips[(size_t)multiClip].notes;
        require(octaveDown.size()==octaveBefore.size()+2,
            "octave-down adds two copies");
        for(int i=0;i<2;++i){
            const auto& source=octaveBefore[(size_t)i];
            require(std::any_of(octaveDown.begin(),octaveDown.end(),
                [&](const auto& n){
                    return n.startTick==source.startTick
                        &&n.channel==source.channel
                        &&(int)n.pitch==(int)source.pitch-12
                        &&n.velocity==source.velocity
                        &&n.lengthTicks==source.lengthTicks
                        &&n.muted==source.muted;
                }),"octave-down preserves timing and dynamics");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==octaveBefore.size(),
            "octave-down Undo restores the original chord");

        // Real navy-blue JUCE buttons: one inversion per chord onset.
        // The separate melody note must not move; Undo and Redo are atomic.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2};
        const auto inversionBefore=midiClips[(size_t)multiClip].notes;
        require(inversionBefore.size()==3
            && inversionBefore[0].startTick==inversionBefore[1].startTick
            && inversionBefore[2].startTick>inversionBefore[1].startTick
            && inversionBefore[0].pitch==60 && inversionBefore[1].pitch==64,
            "inversion chord and separate melody fixture");
        require(wiredPanel.isActionEnabled(15)
            && wiredPanel.clickActionForTest(15),
            "real JUCE inversion-up button is wired");
        const auto inversionUp=midiClips[(size_t)multiClip].notes;
        require(inversionUp.size()==inversionBefore.size()
            && inversionUp[0].pitch==72
            && inversionUp[1].pitch==64
            && inversionUp[2].pitch==67
            && inlineMidiSelectedNotes.size()==3,
            "inversion-up raises only the lowest chord voice by an octave");
        for(size_t i=0;i<inversionBefore.size();++i){
            const auto& original=inversionBefore[i];
            const auto& edited=inversionUp[i];
            require(original.startTick==edited.startTick
                && original.lengthTicks==edited.lengthTicks
                && original.channel==edited.channel
                && original.velocity==edited.velocity
                && original.muted==edited.muted
                && original.probability==edited.probability,
                "inversion-up preserves note timing and MIDI expression");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].pitch==60
            && midiClips[(size_t)multiClip].notes[1].pitch==64,
            "inversion-up Undo restores the chord");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].pitch==72,
            "inversion-up Redo restores the new voicing");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2};
        require(wiredPanel.isActionEnabled(16)
            && wiredPanel.clickActionForTest(16),
            "real JUCE inversion-down button is wired");
        const auto inversionDown=midiClips[(size_t)multiClip].notes;
        require(inversionDown.size()==inversionBefore.size()
            && inversionDown[0].pitch==60
            && inversionDown[1].pitch==52
            && inversionDown[2].pitch==67,
            "inversion-down lowers only the highest chord voice");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].pitch==60
            && midiClips[(size_t)multiClip].notes[1].pitch==64,
            "inversion-down Undo restores the original voicing");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={2};
        const auto isolatedBefore=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiInvertChordsSelected(1)
            && midiClips[(size_t)multiClip].notes.size()==isolatedBefore.size()
            && midiClips[(size_t)multiClip].notes[2].pitch==67,
            "isolated melody note is never inverted as a chord");

        // Drop 2 / Drop 3 are accessible via the real navy JUCE window:
        // C4 E4 G4 B4 -> C4 E4 G3 B4 (Drop 2)
        // C4 E4 G4 B4 -> C4 E3 G4 B4 (Drop 3).
        // A later melody note must stay unchanged. All note expression survives.
        const auto beforeDropFixture=midiClips[(size_t)multiClip].notes;
        require(beforeDropFixture.size()==3,
            "Drop voicings start with the restored three-note fixture");
        std::vector<MidiEngine::NoteEvent> dropNotes;
        for(int i=0;i<4;++i){
            auto n=beforeDropFixture[0];
            n.startTick=240;
            n.lengthTicks=720;
            n.pitch=(std::uint8_t)(i==0?60:i==1?64:i==2?67:71);
            n.channel=(std::uint8_t)(i+1);
            n.velocity=(std::uint8_t)(70+i*7);
            dropNotes.push_back(n);
        }
        auto melody=beforeDropFixture[2];
        melody.startTick=1920;
        melody.pitch=74;
        melody.channel=1;
        dropNotes.push_back(melody);
        require(owner.midiEngine.replaceNotes(dropNotes),
            "Drop voicings create the four-voice chord fixture");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        clearArrangementHistory();
        inlineMidiMode=true;
        activeArrangeTool=0;
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        const auto dropBefore=midiClips[(size_t)multiClip].notes;
        require(dropBefore.size()==5
            &&dropBefore[0].pitch==60&&dropBefore[1].pitch==64
            &&dropBefore[2].pitch==67&&dropBefore[3].pitch==71
            &&dropBefore[4].pitch==74,
            "four-voice voicing fixture order");
        require(wiredPanel.isActionEnabled(17)
            &&wiredPanel.clickActionForTest(17),
            "Drop 2 JUCE button is connected to the MIDI operation");
        const auto drop2=midiClips[(size_t)multiClip].notes;
        require(drop2.size()==5
            &&drop2[0].pitch==60&&drop2[1].pitch==64
            &&drop2[2].pitch==55&&drop2[3].pitch==71
            &&drop2[4].pitch==74
            &&inlineMidiSelectedNotes.size()==5,
            "Drop 2 lowers only the second-highest chord voice");
        for(size_t i=0;i<dropBefore.size();++i){
            const auto& before=dropBefore[i];
            const auto& after=drop2[i];
            require(before.startTick==after.startTick
                &&before.lengthTicks==after.lengthTicks
                &&before.channel==after.channel
                &&before.velocity==after.velocity
                &&before.muted==after.muted
                &&before.probability==after.probability,
                "Drop 2 preserves every non-pitch MIDI property");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[2].pitch==67,
            "Drop 2 Undo restores the original chord");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[2].pitch==55,
            "Drop 2 Redo restores the voicing");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.isActionEnabled(18)
            &&wiredPanel.clickActionForTest(18),
            "Drop 3 JUCE button is connected to the MIDI operation");
        const auto drop3=midiClips[(size_t)multiClip].notes;
        require(drop3.size()==5
            &&drop3[0].pitch==60&&drop3[1].pitch==52
            &&drop3[2].pitch==67&&drop3[3].pitch==71
            &&drop3[4].pitch==74,
            "Drop 3 lowers only the third-highest chord voice");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[1].pitch==64,
            "Drop 3 Undo restores the original chord");
        // An isolated melodic note and a three-note chord cannot be Drop 3.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2};
        const auto rejectedDrop=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiDropVoicingSelected(3)
            &&midiClips[(size_t)multiClip].notes[1].pitch
                ==rejectedDrop[1].pitch,
            "Drop 3 refuses a three-note selection without altering it");

        // The new same-window spacing controls must exercise actual JUCE
        // onClick routing and preserve all note properties except octave.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        const auto spacingBefore=midiClips[(size_t)multiClip].notes;
        require(spacingBefore.size()==5
            &&spacingBefore[0].pitch==60&&spacingBefore[1].pitch==64
            &&spacingBefore[2].pitch==67&&spacingBefore[3].pitch==71,
            "close voicing fixture restored before spacing");
        require(wiredPanel.isActionEnabled(20)
            &&wiredPanel.clickActionForTest(20),
            "open voicing JUCE button dispatches");
        const auto spacingOpen=midiClips[(size_t)multiClip].notes;
        require(spacingOpen.size()==5
            &&spacingOpen[0].pitch==60&&spacingOpen[1].pitch==76
            &&spacingOpen[2].pitch==67&&spacingOpen[3].pitch==83
            &&spacingOpen[4].pitch==74
            &&inlineMidiSelectedNotes.size()==5,
            "open voicing raises alternate chord voices and leaves melody alone");
        for(size_t i=0;i<spacingBefore.size();++i){
            const auto& a=spacingBefore[i];
            const auto& b=spacingOpen[i];
            require(a.startTick==b.startTick
                &&a.lengthTicks==b.lengthTicks
                &&a.channel==b.channel
                &&a.velocity==b.velocity
                &&a.muted==b.muted
                &&a.probability==b.probability
                &&((int)a.pitch%12)==((int)b.pitch%12),
                "open voicing keeps note timing dynamics and pitch class");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[1].pitch==64
            &&midiClips[(size_t)multiClip].notes[3].pitch==71,
            "open voicing single Undo restores the chord");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[1].pitch==76
            &&midiClips[(size_t)multiClip].notes[3].pitch==83,
            "open voicing Redo restores both octave shifts");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.isActionEnabled(19)
            &&wiredPanel.clickActionForTest(19),
            "close voicing JUCE button dispatches");
        const auto spacingClose=midiClips[(size_t)multiClip].notes;
        require(spacingClose.size()==5
            &&spacingClose[0].pitch==60&&spacingClose[1].pitch==64
            &&spacingClose[2].pitch==67&&spacingClose[3].pitch==71
            &&spacingClose[4].pitch==74,
            "close voicing folds the expanded chord into one octave");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[1].pitch==76
            &&midiClips[(size_t)multiClip].notes[3].pitch==83,
            "close voicing Undo restores expanded voices");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[1].pitch==64
            &&midiClips[(size_t)multiClip].notes[3].pitch==71,
            "close voicing Redo restores compact voices");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(!inlineMidiSpaceChordsSelected(false)
            &&midiClips[(size_t)multiClip].notes[1].pitch==64,
            "already compact chord is a no-op");
        // An upper MIDI bound must reject the entire batch atomically.
        auto outOfRangeChord=spacingBefore;
        outOfRangeChord[3].pitch=125;
        require(owner.midiEngine.replaceNotes(outOfRangeChord),
            "set out-of-range voicing fixture");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3};
        const auto beforeRejectedOpen=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiSpaceChordsSelected(true),
            "reject wide voicing above MIDI pitch 127");
        const auto afterRejectedOpen=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<beforeRejectedOpen.size();++i)
            require(beforeRejectedOpen[i].pitch==afterRejectedOpen[i].pitch
                &&beforeRejectedOpen[i].velocity==afterRejectedOpen[i].velocity,
                "rejected voicing never applies a partial edit");
        require(owner.midiEngine.replaceNotes(spacingBefore),
            "restore harmonic spacing fixture");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();

        // The same navy JUCE window can stagger every selected chord's
        // note-ons in either pitch direction, preserving the absolute release.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        const auto strumBefore=midiClips[(size_t)multiClip].notes;
        const auto strumStep=MidiEngine::ticksPerQuarterNote/16;
        require(strumBefore.size()==5
            &&strumBefore[0].startTick==240
            &&strumBefore[1].startTick==240
            &&strumBefore[2].startTick==240
            &&strumBefore[3].startTick==240
            &&strumBefore[4].startTick==1920,
            "strum fixture has one simultaneous chord and isolated melody");

        // Preset buttons only prepare the existing editor settings. They
        // must never dispatch a note edit or add an Undo step on their own.
        auto unchangedAfterPreset=[&]{
            const auto& notes=midiClips[(size_t)multiClip].notes;
            if(notes.size()!=strumBefore.size())return false;
            for(size_t i=0;i<notes.size();++i)
                if(notes[i].startTick!=strumBefore[i].startTick
                    ||notes[i].lengthTicks!=strumBefore[i].lengthTicks
                    ||notes[i].velocity!=strumBefore[i].velocity)return false;
            return true;
        };
        // The real MIDI editor is a transient JUCE component. All controls
        // must survive its destruction and reconstruction via the controller,
        // across selected clips, without ever changing project MIDI notes.
        int sessionSaves=0,sessionDispatches=0;
        savedStrumSettings=InlineMidiStrumSettings{};
        {
            InlineMidiActionsPanel sessionFirst(
                [&](int){++sessionDispatches;return true;},
                []()->InlineMidiActionsPanel::State{return {1,0,4,5};},
                savedStrumSettings,
                [this,&sessionSaves](const InlineMidiStrumSettings& st){
                    savedStrumSettings=st;++sessionSaves;
                });
            require(sessionSaves==0
                &&sessionFirst.strumGapForTest()==60
                &&sessionFirst.strumVelocityNuanceForTest()==0,
                "reopening the editor initially uses previous neutral defaults");
            require(sessionFirst.clickStrumPresetForTest(1)
                &&sessionSaves==1
                &&sessionDispatches==0
                &&savedStrumSettings.gap==90
                &&savedStrumSettings.swing==66
                &&savedStrumSettings.timing==10
                &&savedStrumSettings.dynamics==18
                &&savedStrumSettings.nuance==8
                &&savedStrumSettings.alternate
                &&!savedStrumSettings.preserve
                &&unchangedAfterPreset(),
                "rhythmic guitar preset saves seven parameters with no MIDI action");
            sessionFirst.setStrumGapForTest(135);
            sessionFirst.setStrumVelocityNuanceForTest(11);
            require(savedStrumSettings.gap==135
                &&savedStrumSettings.nuance==11
                &&sessionSaves>=3
                &&sessionDispatches==0
                &&unchangedAfterPreset(),
                "manual slider adjustments are remembered without note editing");
        }
        {
            const int savesBeforeReopen=sessionSaves;
            InlineMidiActionsPanel sessionReopened(
                [&](int){++sessionDispatches;return true;},
                []()->InlineMidiActionsPanel::State{return {1,0,4,5};},
                savedStrumSettings,
                [this,&sessionSaves](const InlineMidiStrumSettings& st){
                    savedStrumSettings=st;++sessionSaves;
                });
            require(sessionSaves==savesBeforeReopen
                &&sessionDispatches==0
                &&sessionReopened.strumGapForTest()==135
                &&sessionReopened.strumSwingForTest()==66
                &&sessionReopened.strumHumanizeForTest()==10
                &&sessionReopened.strumDynamicsForTest()==18
                &&sessionReopened.strumVelocityNuanceForTest()==11
                &&sessionReopened.alternateStrumDirectionForTest()
                &&!sessionReopened.preserveStrumLengthForTest()
                &&unchangedAfterPreset(),
                "a newly opened real JUCE panel restores all session controls");
            sessionReopened.setPreserveStrumLengthForTest(true);
            require(savedStrumSettings.preserve
                &&unchangedAfterPreset(),
                "duration checkbox also persists through real JUCE notifications");
            require(sessionReopened.clickStrumPresetForTest(3)
                &&sessionSaves>savesBeforeReopen
                &&savedStrumSettings.gap==60
                &&savedStrumSettings.swing==50
                &&savedStrumSettings.timing==0
                &&savedStrumSettings.dynamics==0
                &&savedStrumSettings.nuance==0
                &&!savedStrumSettings.alternate
                &&!savedStrumSettings.preserve
                &&unchangedAfterPreset(),
                "reset preset saves neutral session preferences with no edit");
        }
        {
            InlineMidiActionsPanel sessionNeutral(
                [&](int){++sessionDispatches;return true;},
                []()->InlineMidiActionsPanel::State{return {1,0,4,5};},
                savedStrumSettings);
            require(sessionNeutral.strumGapForTest()==60
                &&sessionNeutral.strumSwingForTest()==50
                &&sessionNeutral.strumDynamicsForTest()==0
                &&sessionNeutral.strumVelocityNuanceForTest()==0
                &&!sessionNeutral.alternateStrumDirectionForTest()
                &&!sessionNeutral.preserveStrumLengthForTest()
                &&sessionDispatches==0
                &&unchangedAfterPreset(),
                "reset persists in subsequent editor while MIDI stays untouched");
        }
        // Even malformed in-memory parameters must remain bounded to the
        // existing JUCE slider ranges when restoring a panel.
        InlineMidiStrumSettings corrupted={999,99,999,-999,99,true,true};
        InlineMidiActionsPanel clampedSession(
            [&](int){++sessionDispatches;return true;},
            []()->InlineMidiActionsPanel::State{return {1,0,4,5};},
            corrupted);
        require(clampedSession.strumGapForTest()==240
            &&clampedSession.strumSwingForTest()==75
            &&clampedSession.strumHumanizeForTest()==20
            &&clampedSession.strumDynamicsForTest()==-24
            &&clampedSession.strumVelocityNuanceForTest()==12
            &&clampedSession.alternateStrumDirectionForTest()
            &&clampedSession.preserveStrumLengthForTest()
            &&sessionDispatches==0
            &&unchangedAfterPreset(),
            "session restore clamps invalid values without affecting MIDI notes");
        savedStrumSettings=InlineMidiStrumSettings{};
        require(wiredPanel.clickStrumPresetForTest(0)
            &&wiredPanel.strumGapForTest()==45
            &&wiredPanel.strumSwingForTest()==58
            &&wiredPanel.strumHumanizeForTest()==6
            &&wiredPanel.strumDynamicsForTest()==8
            &&wiredPanel.strumVelocityNuanceForTest()==4
            &&!wiredPanel.preserveStrumLengthForTest()
            &&!wiredPanel.alternateStrumDirectionForTest()
            &&unchangedAfterPreset(),
            "real GUITARE DOUCE button prepares values without editing notes");
        require(wiredPanel.clickStrumPresetForTest(1)
            &&wiredPanel.strumGapForTest()==90
            &&wiredPanel.strumSwingForTest()==66
            &&wiredPanel.strumHumanizeForTest()==10
            &&wiredPanel.strumDynamicsForTest()==18
            &&wiredPanel.strumVelocityNuanceForTest()==8
            &&!wiredPanel.preserveStrumLengthForTest()
            &&wiredPanel.alternateStrumDirectionForTest()
            &&unchangedAfterPreset(),
            "real GUITARE RYTHMIQUE button prepares alternation without edits");
        require(wiredPanel.clickStrumPresetForTest(2)
            &&wiredPanel.strumGapForTest()==120
            &&wiredPanel.strumSwingForTest()==50
            &&wiredPanel.strumHumanizeForTest()==3
            &&wiredPanel.strumDynamicsForTest()==12
            &&wiredPanel.strumVelocityNuanceForTest()==3
            &&wiredPanel.preserveStrumLengthForTest()
            &&!wiredPanel.alternateStrumDirectionForTest()
            &&unchangedAfterPreset(),
            "real PIANO ARPÉGÉ button preserves note duration without edits");
        // Presets are starting points: changing one slider afterwards must
        // not overwrite the other preset controls or silently edit notes.
        wiredPanel.setStrumSwingForTest(70);
        require(wiredPanel.strumSwingForTest()==70
            &&wiredPanel.strumGapForTest()==120
            &&wiredPanel.strumDynamicsForTest()==12
            &&unchangedAfterPreset(),
            "expressive preset remains freely editable before application");
        require(wiredPanel.clickStrumPresetForTest(3)
            &&wiredPanel.strumGapForTest()==60
            &&wiredPanel.strumSwingForTest()==50
            &&wiredPanel.strumHumanizeForTest()==0
            &&wiredPanel.strumDynamicsForTest()==0
            &&wiredPanel.strumVelocityNuanceForTest()==0
            &&!wiredPanel.preserveStrumLengthForTest()
            &&!wiredPanel.alternateStrumDirectionForTest()
            &&unchangedAfterPreset()
            &&!wiredPanel.clickStrumPresetForTest(-1)
            &&!wiredPanel.clickStrumPresetForTest(4),
            "RÉINITIALISER restores every old default without changing MIDI");
        // Prove that a prepared preset really reaches the musical engine
        // only after pressing the existing ÉGRENER button.
        require(wiredPanel.clickStrumPresetForTest(0)
            &&unchangedAfterPreset(),
            "soft-guitar preset does not implicitly apply an edit");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "guitar-soft preset applies only through real strum-up button");
        const auto presetPlayed=midiClips[(size_t)multiClip].notes;
        require(presetPlayed.size()==strumBefore.size()
            &&presetPlayed[0].pitch==60
            &&presetPlayed[0].startTick==240
            &&presetPlayed[1].pitch==64
            &&presetPlayed[1].startTick>240
            &&presetPlayed[2].pitch==67
            &&presetPlayed[2].startTick>presetPlayed[1].startTick
            &&presetPlayed[3].pitch==71
            &&presetPlayed[3].startTick>presetPlayed[2].startTick
            &&presetPlayed[4].pitch==74
            &&presetPlayed[4].startTick==1920,
            "guitar-soft preset produces ordered notes without changing melody");
        undoArrangement(false);
        require(unchangedAfterPreset(),
            "guitar-soft preset result restores in one Undo step");
        require(wiredPanel.clickStrumPresetForTest(3)
            &&wiredPanel.strumGapForTest()==60
            &&wiredPanel.strumVelocityNuanceForTest()==0
            &&unchangedAfterPreset(),
            "reset returns to neutral settings for all previous MIDI tests");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.isActionEnabled(21)
            &&wiredPanel.clickActionForTest(21),
            "real JUCE strum-up button dispatches");
        const auto strumUp=midiClips[(size_t)multiClip].notes;
        require(strumUp.size()==5
            &&inlineMidiSelectedNotes.size()==5
            &&strumUp[0].pitch==60&&strumUp[0].startTick==240
            &&strumUp[1].pitch==64&&strumUp[1].startTick==240+strumStep
            &&strumUp[2].pitch==67&&strumUp[2].startTick==240+2*strumStep
            &&strumUp[3].pitch==71&&strumUp[3].startTick==240+3*strumStep
            &&strumUp[4].pitch==74&&strumUp[4].startTick==1920,
            "strum-up plays chord low to high without moving the melody");
        for(size_t i=0;i<strumBefore.size();++i){
            const auto& original=strumBefore[i];
            const auto& edited=strumUp[i];
            require(original.startTick+original.lengthTicks
                ==edited.startTick+edited.lengthTicks
                &&original.pitch==edited.pitch
                &&original.velocity==edited.velocity
                &&original.channel==edited.channel
                &&original.muted==edited.muted
                &&original.probability==edited.probability,
                "strum-up preserves release, pitch, velocity and MIDI expression");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[1].startTick==240
            &&midiClips[(size_t)multiClip].notes[3].startTick==240,
            "strum-up Undo restores synchronous chord attacks");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[3].startTick
                ==240+3*strumStep,
            "strum-up Redo restores the individual attacks");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.isActionEnabled(22)
            &&wiredPanel.clickActionForTest(22),
            "real JUCE strum-down button dispatches");
        const auto strumDown=midiClips[(size_t)multiClip].notes;
        require(strumDown.size()==5
            &&strumDown[0].pitch==71&&strumDown[0].startTick==240
            &&strumDown[1].pitch==67&&strumDown[1].startTick==240+strumStep
            &&strumDown[2].pitch==64&&strumDown[2].startTick==240+2*strumStep
            &&strumDown[3].pitch==60&&strumDown[3].startTick==240+3*strumStep
            &&strumDown[4].pitch==74&&strumDown[4].startTick==1920
            &&inlineMidiSelectedNotes.size()==5,
            "strum-down plays chord high to low, preserving note selection");
        for(const auto& n:strumDown)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& source){
                    return source.pitch==n.pitch&&source.channel==n.channel
                        &&source.velocity==n.velocity
                        &&source.muted==n.muted
                        &&source.probability==n.probability
                        &&source.startTick+source.lengthTicks
                            ==n.startTick+n.lengthTicks;
                }),"strum-down preserves every MIDI release and expression");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].pitch==60
            &&midiClips[(size_t)multiClip].notes[3].pitch==71
            &&midiClips[(size_t)multiClip].notes[3].startTick==240,
            "strum-down Undo restores chord order and original timing");

        // Change the actual JUCE slider and click the actual buttons.
        // The old 60-tick behaviour remains the default; customized values
        // are routed through the same validated Arrangement MIDI dispatcher.
        require(wiredPanel.strumGapForTest()==60,
            "new strum slider defaults to the former 60-tick attack gap");
        wiredPanel.setStrumGapForTest(120);
        require(wiredPanel.strumGapForTest()==120,
            "real JUCE slider accepts a strong 120-tick gap");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "custom strong strum-up button dispatches through slider");
        const auto strumStrong=midiClips[(size_t)multiClip].notes;
        require(strumStrong.size()==5
            &&strumStrong[0].startTick==240
            &&strumStrong[1].startTick==360
            &&strumStrong[2].startTick==480
            &&strumStrong[3].startTick==600
            &&strumStrong[4].startTick==1920,
            "strong 120-tick strum spreads chord while preserving solo melody");
        for(const auto& n:strumStrong)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& original){
                    return original.pitch==n.pitch
                        &&original.channel==n.channel
                        &&original.velocity==n.velocity
                        &&original.startTick+original.lengthTicks
                             ==n.startTick+n.lengthTicks;
                }),"strong strum preserves MIDI pitch, dynamics and releases");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[3].startTick==240,
            "custom strum Undo restores original attack times");
        wiredPanel.setStrumGapForTest(15);
        require(wiredPanel.strumGapForTest()==15,
            "real JUCE slider accepts subtle 15-tick spacing");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(22),
            "custom subtle strum-down button dispatches through slider");
        const auto strumSubtle=midiClips[(size_t)multiClip].notes;
        require(strumSubtle.size()==5
            &&strumSubtle[0].pitch==71&&strumSubtle[0].startTick==240
            &&strumSubtle[1].pitch==67&&strumSubtle[1].startTick==255
            &&strumSubtle[2].pitch==64&&strumSubtle[2].startTick==270
            &&strumSubtle[3].pitch==60&&strumSubtle[3].startTick==285
            &&strumSubtle[4].pitch==74&&strumSubtle[4].startTick==1920,
            "subtle 15-tick strum plays top-down with no melody changes");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].pitch==60
            &&midiClips[(size_t)multiClip].notes[3].pitch==71
            &&midiClips[(size_t)multiClip].notes[3].startTick==240,
            "custom subtle strum Undo restores notes and timing");
        wiredPanel.setStrumGapForTest(60);
        require(!inlineMidiExecuteAction(2601,panelClipId,false)
            &&!inlineMidiExecuteAction(2841,panelClipId,false)
            &&!inlineMidiExecuteAction(3141,panelClipId,false),
            "dispatcher rejects invalid custom strum sizes");
        require(!inlineMidiStrumChordsSelected(true,0)
            &&!inlineMidiStrumChordsSelected(false,255)
            &&midiClips[(size_t)multiClip].notes[3].startTick==240,
            "engine rejects invalid custom spacing before editing");

        // Preserve duration is off by default: legacy fixed note-off remains
        // unchanged, while the new JUCE checkbox can opt into a moving release.
        require(!wiredPanel.preserveStrumLengthForTest(),
            "strum checkbox defaults to preserving the original note release");
        wiredPanel.setPreserveStrumLengthForTest(true);
        require(wiredPanel.preserveStrumLengthForTest(),
            "real JUCE checkbox toggles preserve note duration");
        wiredPanel.setStrumGapForTest(120);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "preserve-duration strum-up dispatches through JUCE checkbox");
        const auto strumFullLength=midiClips[(size_t)multiClip].notes;
        require(strumFullLength.size()==5
            &&strumFullLength[0].startTick==240
            &&strumFullLength[1].startTick==360
            &&strumFullLength[2].startTick==480
            &&strumFullLength[3].startTick==600
            &&strumFullLength[4].startTick==1920,
            "preserve-duration strum obeys slider and leaves melody alone");
        for(size_t i=0;i<strumBefore.size();++i){
            const auto& old=strumBefore[i];
            const auto& now=strumFullLength[i];
            require(old.lengthTicks==now.lengthTicks
                &&old.pitch==now.pitch&&old.velocity==now.velocity
                &&old.channel==now.channel&&old.muted==now.muted
                &&old.probability==now.probability,
                "preserve-duration strum moves note-offs without changing length or expression");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[1].startTick==240
            &&midiClips[(size_t)multiClip].notes[1].lengthTicks
                ==strumBefore[1].lengthTicks,
            "preserve-duration strum Undo restores original start and length");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[3].startTick==600
            &&midiClips[(size_t)multiClip].notes[3].lengthTicks
                ==strumBefore[3].lengthTicks,
            "preserve-duration strum Redo restores shifted attack and original length");
        undoArrangement(false);
        wiredPanel.setStrumGapForTest(60);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(22),
            "preserve-duration strum-down JUCE button is wired");
        const auto fullLengthDown=midiClips[(size_t)multiClip].notes;
        require(fullLengthDown.size()==5
            &&fullLengthDown[0].pitch==71&&fullLengthDown[0].startTick==240
            &&fullLengthDown[1].pitch==67&&fullLengthDown[1].startTick==300
            &&fullLengthDown[2].pitch==64&&fullLengthDown[2].startTick==360
            &&fullLengthDown[3].pitch==60&&fullLengthDown[3].startTick==420
            &&fullLengthDown[4].pitch==74&&fullLengthDown[4].startTick==1920,
            "preserve-duration strum-down plays high to low");
        for(const auto& edited:fullLengthDown)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& old){
                    return old.pitch==edited.pitch
                        &&old.channel==edited.channel
                        &&old.lengthTicks==edited.lengthTicks
                        &&old.velocity==edited.velocity;
                }),"preserve-duration strum-down keeps the note lengths");
        undoArrangement(false);
        wiredPanel.setPreserveStrumLengthForTest(false);
        require(!wiredPanel.preserveStrumLengthForTest(),
            "unchecking restore the existing fixed-release behaviour");
        // The new note-off mode refuses a batch crossing the clip end
        // before applying any edits to any selected notes.
        const auto testClipEnd=MidiEngine::secondsToTick(
            midiClips[(size_t)multiClip].lengthSeconds,owner.tempoBpm);
        require(testClipEnd>960,"voicing test clip has space for the chord");
        auto nearClipEnd=strumBefore;
        for(int k=0;k<4;++k){
            nearClipEnd[(size_t)k].startTick=testClipEnd-720-60;
            nearClipEnd[(size_t)k].lengthTicks=720;
        }
        require(owner.midiEngine.replaceNotes(nearClipEnd),
            "load chord close to end of MIDI clip");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={1,2,3,4};
        const auto beforeClipRejection=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiStrumChordsSelected(true,60,true),
            "preserve-duration rejects moving note-offs outside the clip");
        const auto afterClipRejection=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<beforeClipRejection.size();++i)
            require(beforeClipRejection[i].startTick==afterClipRejection[i].startTick
                &&beforeClipRejection[i].lengthTicks==afterClipRejection[i].lengthTicks,
                "rejected release extension is atomic and cannot truncate notes");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore original chord after preserve-duration clip-limit test");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(!inlineMidiExecuteAction(3201,panelClipId,false)
            &&!inlineMidiExecuteAction(3441,panelClipId,false)
            &&!inlineMidiExecuteAction(3501,panelClipId,false)
            &&!inlineMidiExecuteAction(3741,panelClipId,false),
            "preserve-duration action dispatcher rejects invalid tick values");

        // Alternating strums act on a sequence of complete simultaneous chords.
        // An isolated melody between chord 2 and 3 must not toggle the direction.
        require(!wiredPanel.alternateStrumDirectionForTest(),
            "alternate direction starts disabled, preserving previous behaviour");
        std::vector<MidiEngine::NoteEvent> alternatingFixture;
        for(const std::int64_t onset:{std::int64_t(240),
                                      std::int64_t(1080),
                                      std::int64_t(2880)}){
            for(size_t k=0;k<4;++k){
                auto note=strumBefore[k];
                note.startTick=onset;
                alternatingFixture.push_back(note);
            }
        }
        alternatingFixture.push_back(strumBefore[4]); // isolated melody at 1920
        require(owner.midiEngine.replaceNotes(alternatingFixture),
            "load three independent chord onsets with one isolated melody");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        const auto alternateBefore=midiClips[(size_t)multiClip].notes;
        require(alternateBefore.size()==13,
            "alternating strum fixture has twelve chord notes and a melody");
        auto hasStrumNote=[](const std::vector<MidiEngine::NoteEvent>& notes,
                             std::int64_t tick,int pitch){
            return std::any_of(notes.begin(),notes.end(),[&](const auto& n){
                return n.startTick==tick&&(int)n.pitch==pitch;
            });
        };
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(true);
        require(wiredPanel.alternateStrumDirectionForTest(),
            "real JUCE checkbox enables alternating MIDI chord strum");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)alternateBefore.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(21),
            "real strum-up JUCE button dispatches alternating chord mode");
        const auto alternatingUp=midiClips[(size_t)multiClip].notes;
        require(alternatingUp.size()==alternateBefore.size()
            &&inlineMidiSelectedNotes.size()==alternateBefore.size()
            &&hasStrumNote(alternatingUp,240,60)
            &&hasStrumNote(alternatingUp,300,64)
            &&hasStrumNote(alternatingUp,360,67)
            &&hasStrumNote(alternatingUp,420,71)
            &&hasStrumNote(alternatingUp,1080,71)
            &&hasStrumNote(alternatingUp,1140,67)
            &&hasStrumNote(alternatingUp,1200,64)
            &&hasStrumNote(alternatingUp,1260,60)
            &&hasStrumNote(alternatingUp,2880,60)
            &&hasStrumNote(alternatingUp,2940,64)
            &&hasStrumNote(alternatingUp,3000,67)
            &&hasStrumNote(alternatingUp,3060,71)
            &&hasStrumNote(alternatingUp,1920,74),
            "alternating strum follows up-down-up across a separate melody");
        for(const auto& note:alternatingUp)
            require(std::any_of(alternateBefore.begin(),alternateBefore.end(),
                [&](const MidiEngine::NoteEvent& source){
                    return source.pitch==note.pitch
                        &&source.channel==note.channel
                        &&source.velocity==note.velocity
                        &&source.muted==note.muted
                        &&source.probability==note.probability
                        &&source.startTick+source.lengthTicks
                            ==note.startTick+note.lengthTicks;
                }),"alternating strum keeps absolute releases and MIDI expression");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,1080,60)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,2880,71),
            "alternating strum Undo restores all three chords atomically");
        undoArrangement(true);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,1260,60)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,3060,71),
            "alternating strum Redo replays all three chord directions");
        undoArrangement(false);
        // The second button starts descending, then alternates upward,
        // in preserve-duration mode. The melody never changes.
        wiredPanel.setPreserveStrumLengthForTest(true);
        wiredPanel.setStrumGapForTest(120);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)alternateBefore.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(22),
            "real strum-down button starts alternate mode with duration preserved");
        const auto alternateFullLength=midiClips[(size_t)multiClip].notes;
        require(alternateFullLength.size()==alternateBefore.size()
            &&hasStrumNote(alternateFullLength,240,71)
            &&hasStrumNote(alternateFullLength,360,67)
            &&hasStrumNote(alternateFullLength,480,64)
            &&hasStrumNote(alternateFullLength,600,60)
            &&hasStrumNote(alternateFullLength,1080,60)
            &&hasStrumNote(alternateFullLength,1200,64)
            &&hasStrumNote(alternateFullLength,1320,67)
            &&hasStrumNote(alternateFullLength,1440,71)
            &&hasStrumNote(alternateFullLength,2880,71)
            &&hasStrumNote(alternateFullLength,3000,67)
            &&hasStrumNote(alternateFullLength,3120,64)
            &&hasStrumNote(alternateFullLength,3240,60)
            &&hasStrumNote(alternateFullLength,1920,74),
            "duration-preserving alternating strum follows down-up-down");
        for(const auto& note:alternateFullLength)
            require(std::any_of(alternateBefore.begin(),alternateBefore.end(),
                [&](const MidiEngine::NoteEvent& source){
                    return source.pitch==note.pitch
                        &&source.channel==note.channel
                        &&source.lengthTicks==note.lengthTicks
                        &&source.velocity==note.velocity
                        &&source.muted==note.muted
                        &&source.probability==note.probability;
                }),"alternate strum keeps every note's original length and dynamics");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,240,60)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,1080,71),
            "duration-preserving alternate Undo restores all chords");
        wiredPanel.setAlternateStrumDirectionForTest(false);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setStrumGapForTest(60);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)alternateBefore.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(21),
            "disabling alternating strum restores one direction for all chords");
        const auto noAlternation=midiClips[(size_t)multiClip].notes;
        require(hasStrumNote(noAlternation,240,60)
            &&hasStrumNote(noAlternation,1080,60)
            &&hasStrumNote(noAlternation,2880,60)
            &&hasStrumNote(noAlternation,1260,71),
            "with alternation disabled every chord starts from its lowest voice");
        undoArrangement(false);
        // Failure in chord 2 must not partially apply a successful chord 1.
        auto rejectSecondChord=alternateBefore;
        const auto shortChordVoice=std::find_if(rejectSecondChord.begin(),
            rejectSecondChord.end(),[](const MidiEngine::NoteEvent& n){
                return n.startTick==1080&&n.pitch==64;
            });
        require(shortChordVoice!=rejectSecondChord.end(),
            "second chord contains the intended short-note test voice");
        shortChordVoice->lengthTicks=60;
        require(owner.midiEngine.replaceNotes(rejectSecondChord),
            "load short second chord for atomic alternation validation");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)rejectSecondChord.size();++i)
            inlineMidiSelectedNotes.insert(i);
        const auto alternatingRejectBefore=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiStrumChordsSelected(true,60,false,true),
            "alternating strum detects short notes in a later chord");
        const auto alternatingRejectAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<alternatingRejectBefore.size();++i)
            require(alternatingRejectAfter[i].startTick
                    ==alternatingRejectBefore[i].startTick
                &&alternatingRejectAfter[i].lengthTicks
                    ==alternatingRejectBefore[i].lengthTicks,
                "later-chord error cannot partially edit earlier chords");
        require(!inlineMidiExecuteAction(3801,panelClipId,false)
            &&!inlineMidiExecuteAction(4041,panelClipId,false)
            &&!inlineMidiExecuteAction(4101,panelClipId,false)
            &&!inlineMidiExecuteAction(4341,panelClipId,false)
            &&!inlineMidiExecuteAction(4401,panelClipId,false)
            &&!inlineMidiExecuteAction(4641,panelClipId,false)
            &&!inlineMidiExecuteAction(4701,panelClipId,false)
            &&!inlineMidiExecuteAction(4941,panelClipId,false),
            "alternate strum dispatcher refuses invalid timing values");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore initial chord fixture after alternate-direction tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};

        // Swing never changes the straight strum at 50%. Test the real JUCE
        // slider plus the existing up/down buttons, and all time-domain data.
        require(wiredPanel.strumSwingForTest()==50,
            "strum swing defaults to the previous straight 50 percent");
        wiredPanel.setStrumSwingForTest(75);
        require(wiredPanel.strumSwingForTest()==75,
            "real JUCE swing slider reaches a pronounced 75 percent");
        wiredPanel.setStrumGapForTest(120);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "real JUCE up button applies swing from the slider");
        const auto swungUp=midiClips[(size_t)multiClip].notes;
        require(swungUp.size()==5
            &&hasStrumNote(swungUp,240,60)
            &&hasStrumNote(swungUp,420,64)
            &&hasStrumNote(swungUp,480,67)
            &&hasStrumNote(swungUp,660,71)
            &&hasStrumNote(swungUp,1920,74),
            "75 percent swing makes alternating long-short gaps at 120 ticks");
        for(const auto& moved:swungUp)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& old){
                    return old.pitch==moved.pitch
                        &&old.channel==moved.channel
                        &&old.velocity==moved.velocity
                        &&old.muted==moved.muted
                        &&old.probability==moved.probability
                        &&old.startTick+old.lengthTicks
                            ==moved.startTick+moved.lengthTicks;
                }),"swing preserves velocity and release in default mode");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,240,64)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,240,71),
            "swung MIDI strum Undo restores simultaneous notes");
        undoArrangement(true);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,420,64)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,660,71),
            "swung MIDI strum Redo restores exact long-short timing");
        undoArrangement(false);
        // Use both checkbox controls at once. The second button must preserve
        // note lengths and start from the treble voice.
        wiredPanel.setPreserveStrumLengthForTest(true);
        wiredPanel.setStrumSwingForTest(66);
        wiredPanel.setStrumGapForTest(60);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(22),
            "real JUCE down button applies 66 percent swing with duration");
        const auto swungDown=midiClips[(size_t)multiClip].notes;
        require(swungDown.size()==5
            &&hasStrumNote(swungDown,240,71)
            &&hasStrumNote(swungDown,319,67)
            &&hasStrumNote(swungDown,360,64)
            &&hasStrumNote(swungDown,439,60)
            &&hasStrumNote(swungDown,1920,74),
            "66 percent swing follows rounded MIDI ticks from treble to bass");
        for(const auto& moved:swungDown)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& old){
                    return old.pitch==moved.pitch
                        &&old.channel==moved.channel
                        &&old.velocity==moved.velocity
                        &&old.lengthTicks==moved.lengthTicks;
                }),"swung descending chord keeps note lengths when requested");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,240,60)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,240,71),
            "descending swung MIDI chord Undo");
        // A sung melody between three chords may not consume a swing pair
        // or change alternating direction.
        require(owner.midiEngine.replaceNotes(alternatingFixture),
            "load three chords for alternating swung strum");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(75);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(true);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)midiClips[(size_t)multiClip].notes.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(21),
            "swung alternation dispatches from real JUCE controls");
        const auto swungAlternate=midiClips[(size_t)multiClip].notes;
        require(swungAlternate.size()==13
            &&hasStrumNote(swungAlternate,240,60)
            &&hasStrumNote(swungAlternate,330,64)
            &&hasStrumNote(swungAlternate,360,67)
            &&hasStrumNote(swungAlternate,450,71)
            &&hasStrumNote(swungAlternate,1080,71)
            &&hasStrumNote(swungAlternate,1170,67)
            &&hasStrumNote(swungAlternate,1200,64)
            &&hasStrumNote(swungAlternate,1290,60)
            &&hasStrumNote(swungAlternate,2880,60)
            &&hasStrumNote(swungAlternate,2970,64)
            &&hasStrumNote(swungAlternate,3000,67)
            &&hasStrumNote(swungAlternate,3090,71)
            &&hasStrumNote(swungAlternate,1920,74),
            "swing and chord alternation combine without affecting solo melody");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,1080,60)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,2880,71),
            "swung alternating chords Undo atomically");
        // Invalid packet or out-of-range swing must never create an Undo step.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)midiClips[(size_t)multiClip].notes.size();++i)
            inlineMidiSelectedNotes.insert(i);
        const int invalidSwingPacket=500000+(0*26+25)*256+241;
        require(!inlineMidiExecuteAction(invalidSwingPacket,panelClipId,false)
            &&!inlineMidiExecuteAction(500000+8*26*256,panelClipId,false)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,49)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,76),
            "MIDI dispatcher and engine reject invalid swing and gap values");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore chord fixture after swung strum tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};

        // A seeded, bounded humanisation creates reproducible deviations
        // while keeping the original melody, chord order, and note releases.
        require(wiredPanel.strumHumanizeForTest()==0,
            "strum humanisation defaults to zero without changing earlier projects");
        wiredPanel.setStrumHumanizeForTest(20);
        require(wiredPanel.strumHumanizeForTest()==20,
            "real JUCE humanisation slider accepts the full twenty-tick range");
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(75);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "real strum-up JUCE callback applies seeded timing humanisation");
        const auto humanised=midiClips[(size_t)multiClip].notes;
        require(humanised.size()==5
            &&inlineMidiSelectedNotes.size()==5,
            "humanisation maintains every selected note");
        auto findPitch=[](const std::vector<MidiEngine::NoteEvent>& notes,
                          int pitch)->const MidiEngine::NoteEvent*{
            const auto it=std::find_if(notes.begin(),notes.end(),
                [pitch](const MidiEngine::NoteEvent& n){
                    return (int)n.pitch==pitch;
                });
            return it==notes.end()?nullptr:&*it;
        };
        const auto* humBass=findPitch(humanised,60);
        const auto* humMid1=findPitch(humanised,64);
        const auto* humMid2=findPitch(humanised,67);
        const auto* humTop=findPitch(humanised,71);
        const auto* humMelody=findPitch(humanised,74);
        require(humBass&&humMid1&&humMid2&&humTop&&humMelody,
            "all humanised chord voices and the standalone melody are present");
        require(humBass->startTick==240
            &&humMid1->startTick>=320&&humMid1->startTick<=340
            &&humMid2->startTick>=350&&humMid2->startTick<=370
            &&humTop->startTick>=430&&humTop->startTick<=470
            &&humBass->startTick<humMid1->startTick
            &&humMid1->startTick<humMid2->startTick
            &&humMid2->startTick<humTop->startTick
            &&humMelody->startTick==1920,
            "humanisation stays within the swing gaps without reordering voices");
        for(const auto& moved:humanised)
            require(std::any_of(strumBefore.begin(),strumBefore.end(),
                [&](const MidiEngine::NoteEvent& original){
                    return original.pitch==moved.pitch
                        &&original.channel==moved.channel
                        &&original.velocity==moved.velocity
                        &&original.muted==moved.muted
                        &&original.probability==moved.probability
                        &&original.startTick+original.lengthTicks
                            ==moved.startTick+moved.lengthTicks;
                }),"humanisation changes attack times but not releases or expression");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,240,64),
            "humanised chord Undo restores its synchronous onset");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes.size()==humanised.size(),
            "humanised chord Redo restores the complete note set");
        for(size_t k=0;k<humanised.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].startTick
                    ==humanised[k].startTick
                &&midiClips[(size_t)multiClip].notes[k].lengthTicks
                    ==humanised[k].lengthTicks,
                "humanised chord Redo restores exact deterministic timing");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "repeat humanised chord click with unchanged JUCE controls");
        const auto repeatHumanised=midiClips[(size_t)multiClip].notes;
        require(repeatHumanised.size()==humanised.size(),
            "repeated humanisation maintains the MIDI note count");
        for(size_t k=0;k<humanised.size();++k)
            require(repeatHumanised[k].startTick==humanised[k].startTick
                &&repeatHumanised[k].lengthTicks==humanised[k].lengthTicks
                &&repeatHumanised[k].velocity==humanised[k].velocity,
                "humanisation is reproducible from the same original clip");
        undoArrangement(false);
        // All options can be combined on multiple chords; unrelated notes
        // stay fixed, even when the humanised direction alternates.
        require(owner.midiEngine.replaceNotes(alternatingFixture),
            "restore three-chord sequence before combined humanisation test");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        const auto humanisedFixture=midiClips[(size_t)multiClip].notes;
        wiredPanel.setStrumSwingForTest(66);
        wiredPanel.setStrumGapForTest(120);
        wiredPanel.setPreserveStrumLengthForTest(true);
        wiredPanel.setAlternateStrumDirectionForTest(true);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)humanisedFixture.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(22),
            "humanisation integrates with preserve duration and alternate direction");
        const auto combinedHumanised=midiClips[(size_t)multiClip].notes;
        require(combinedHumanised.size()==13
            &&hasStrumNote(combinedHumanised,1920,74)
            &&hasStrumNote(combinedHumanised,240,71)
            &&hasStrumNote(combinedHumanised,1080,60)
            &&hasStrumNote(combinedHumanised,2880,71),
            "the three chords alternate while standalone melody remains fixed");
        for(const auto& n:combinedHumanised)
            require(std::any_of(humanisedFixture.begin(),humanisedFixture.end(),
                [&](const MidiEngine::NoteEvent& orig){
                    return n.pitch==orig.pitch&&n.channel==orig.channel
                        &&n.velocity==orig.velocity&&n.muted==orig.muted
                        &&n.probability==orig.probability
                        &&n.lengthTicks==orig.lengthTicks;
                }),"combined humanisation preserves note lengths and expression");
        undoArrangement(false);
        require(hasStrumNote(midiClips[(size_t)multiClip].notes,1080,71)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,2880,60),
            "humanised alternating chords Undo preserves complete progression");
        // Invalid packets or out-of-range amounts must never be applied.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)midiClips[(size_t)multiClip].notes.size();++i)
            inlineMidiSelectedNotes.insert(i);
        const int invalidHumanPacket=600000+(0*26*21+20)*256+241;
        require(!inlineMidiExecuteAction(invalidHumanPacket,panelClipId,false)
            &&!inlineMidiExecuteAction(600000+8*26*21*256,panelClipId,false)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,50,-1)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,50,21),
            "engine rejects invalid humanisation and action packets");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore initial MIDI fixture after humanisation regression tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumHumanizeForTest(0);
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};

        // Dynamics accent the VOICE PLAYING ORDER, not pitch order. The
        // original first attack is unchanged; the last is fully emphasized.
        require(wiredPanel.strumDynamicsForTest()==0,
            "strum dynamics default to zero, preserving original MIDI velocity");
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumHumanizeForTest(0);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        wiredPanel.setStrumDynamicsForTest(24);
        require(wiredPanel.strumDynamicsForTest()==24,
            "real JUCE dynamics slider accepts 24 velocity units");
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "actual JUCE strum-up callback applies progressive MIDI velocity");
        const auto accentedUp=midiClips[(size_t)multiClip].notes;
        require(accentedUp.size()==5&&inlineMidiSelectedNotes.size()==5,
            "accented strum keeps the MIDI note selection");
        for(size_t i=0;i<5;++i){
            const auto& before=strumBefore[i];
            const auto& after=accentedUp[i];
            require(before.pitch==after.pitch
                &&before.channel==after.channel
                &&before.muted==after.muted
                &&before.probability==after.probability
                &&before.startTick+before.lengthTicks
                    ==after.startTick+after.lengthTicks,
                "accented strum keeps pitches, articulation and releases");
            const int added=i<4?(int)i*8:0;
            require((int)after.velocity==juce::jlimit(
                    1,127,(int)before.velocity+added),
                "positive dynamics accent progresses 0 8 16 24 per chord");
        }
        undoArrangement(false);
        for(size_t i=0;i<5;++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                    ==strumBefore[i].velocity
                &&midiClips[(size_t)multiClip].notes[i].startTick
                    ==strumBefore[i].startTick,
                "progressive dynamics Undo restores every note and attack");
        undoArrangement(true);
        for(size_t i=0;i<5;++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                    ==accentedUp[i].velocity,
                "progressive dynamics Redo restores all MIDI velocities");
        undoArrangement(false);
        wiredPanel.setStrumDynamicsForTest(-24);
        wiredPanel.setPreserveStrumLengthForTest(true);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(22),
            "real JUCE descending strum applies negative dynamics slope");
        const auto accentedDown=midiClips[(size_t)multiClip].notes;
        require(accentedDown.size()==5
            &&accentedDown[0].pitch==71
            &&accentedDown[1].pitch==67
            &&accentedDown[2].pitch==64
            &&accentedDown[3].pitch==60,
            "descending dynamic strum respects playing order");
        const int playingPitch[4]={71,67,64,60};
        for(int i=0;i<4;++i){
            const auto* after=findPitch(accentedDown,playingPitch[i]);
            const auto* before=findPitch(strumBefore,playingPitch[i]);
            require(after&&before
                &&(int)after->velocity==juce::jlimit(
                    1,127,(int)before->velocity-i*8)
                &&after->lengthTicks==before->lengthTicks,
                "descending dynamics fade 0 8 16 24 and preserve duration");
        }
        require(accentedDown[4].pitch==74
            &&accentedDown[4].velocity==strumBefore[4].velocity,
            "dynamic strum does not change the isolated melody");
        undoArrangement(false);
        // Saturation stays within playable MIDI velocity 1...127.
        auto dynamicExtreme=strumBefore;
        dynamicExtreme[0].velocity=1;
        dynamicExtreme[1].velocity=126;
        dynamicExtreme[2].velocity=127;
        dynamicExtreme[3].velocity=126;
        require(owner.midiEngine.replaceNotes(dynamicExtreme),
            "load extreme dynamics fixture");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumDynamicsForTest(24);
        wiredPanel.setPreserveStrumLengthForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "dynamics applied with near-saturated note velocities");
        const auto dynamicClamped=midiClips[(size_t)multiClip].notes;
        require(dynamicClamped[0].velocity==1
            &&dynamicClamped[1].velocity==127
            &&dynamicClamped[2].velocity==127
            &&dynamicClamped[3].velocity==127
            &&dynamicClamped[4].velocity==strumBefore[4].velocity,
            "dynamics never exceeds MIDI range or alters untouched melody");
        undoArrangement(false);
        // Combine dynamic and swing with timing humanisation and direction
        // alternation. The first voice of each chord keeps its velocity.
        require(owner.midiEngine.replaceNotes(alternatingFixture),
            "restore three chords before combined dynamic MIDI test");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        const auto dynamicBefore=midiClips[(size_t)multiClip].notes;
        wiredPanel.setStrumGapForTest(120);
        wiredPanel.setStrumSwingForTest(66);
        wiredPanel.setStrumHumanizeForTest(10);
        wiredPanel.setStrumDynamicsForTest(-18);
        wiredPanel.setPreserveStrumLengthForTest(true);
        wiredPanel.setAlternateStrumDirectionForTest(true);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)dynamicBefore.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(22),
            "all strum sliders and two checkboxes dispatch together");
        const auto dynamicsCombined=midiClips[(size_t)multiClip].notes;
        require(dynamicsCombined.size()==13
            &&inlineMidiSelectedNotes.size()==13
            &&hasStrumNote(dynamicsCombined,240,71)
            &&hasStrumNote(dynamicsCombined,1080,60)
            &&hasStrumNote(dynamicsCombined,2880,71)
            &&hasStrumNote(dynamicsCombined,1920,74),
            "dynamic alternation keeps first note and isolated melody timings");
        for(const auto& n:dynamicsCombined){
            const bool melody=n.pitch==74;
            const auto original=std::find_if(dynamicBefore.begin(),
                dynamicBefore.end(),[&](const MidiEngine::NoteEvent& old){
                    return old.pitch==n.pitch&&old.channel==n.channel
                        &&(melody||old.startTick/960==n.startTick/960);
                });
            require(original!=dynamicBefore.end()
                &&original->lengthTicks==n.lengthTicks
                &&original->muted==n.muted
                &&original->probability==n.probability
                &&n.velocity>=1&&n.velocity<=127,
                "combined dynamics preserve note durations and MIDI range");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==dynamicBefore.size()
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,1080,71)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,2880,60),
            "dynamics with alternation Undo is a single edit");
        // Invalid packed values and out-of-range slope cannot mutate notes.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)dynamicBefore.size();++i)
            inlineMidiSelectedNotes.insert(i);
        const int badDynamicPacket=2000000+24*256+241;
        require(!inlineMidiExecuteAction(badDynamicPacket,panelClipId,false)
            &&!inlineMidiExecuteAction(2000000+8*26*21*49*256,panelClipId,false)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,50,0,25)
            &&!inlineMidiStrumChordsSelected(false,60,true,true,50,0,-25),
            "invalid dynamic strum action and slope are rejected atomically");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore original strum fixture after dynamics tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumHumanizeForTest(0);
        wiredPanel.setStrumDynamicsForTest(0);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};

        // Humanisation of velocities is separate from the earlier timing
        // control, and must leave the first chord voice and isolated melody
        // untouched. This is exercised through the actual JUCE button.
        require(wiredPanel.strumVelocityNuanceForTest()==0,
            "MIDI velocity nuance defaults to zero for legacy projects");
        wiredPanel.setStrumVelocityNuanceForTest(12);
        require(wiredPanel.strumVelocityNuanceForTest()==12,
            "JUCE nuance slider sets the twelve-unit dynamic variation");
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumHumanizeForTest(0);
        wiredPanel.setStrumDynamicsForTest(0);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "real JUCE strum-up button applies velocity humanisation");
        const auto nuancedUp=midiClips[(size_t)multiClip].notes;
        require(nuancedUp.size()==strumBefore.size()
            &&inlineMidiSelectedNotes.size()==strumBefore.size(),
            "velocity humanisation retains all MIDI notes and selection");
        bool nuanceChanged=false;
        for(size_t i=0;i<strumBefore.size();++i){
            const auto& original=strumBefore[i];
            const auto& edited=nuancedUp[i];
            require(edited.pitch==original.pitch
                &&edited.channel==original.channel
                &&edited.muted==original.muted
                &&edited.probability==original.probability
                &&edited.startTick+edited.lengthTicks
                    ==original.startTick+original.lengthTicks,
                "velocity humanisation preserves every MIDI note release and channel");
            const int delta=(int)edited.velocity-(int)original.velocity;
            require(std::abs(delta)<=12
                &&(i==0||i==4?delta==0:true)
                &&edited.velocity>=1&&edited.velocity<=127,
                "nuance cannot change first voice or melody, or exceed MIDI limits");
            if(i>0&&i<4&&delta!=0)nuanceChanged=true;
        }
        require(nuanceChanged,
            "nonzero dynamic humanisation produces a real velocity variation");
        undoArrangement(false);
        for(size_t i=0;i<strumBefore.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                    ==strumBefore[i].velocity
                &&midiClips[(size_t)multiClip].notes[i].startTick
                    ==strumBefore[i].startTick,
                "velocity nuance Undo restores original timing and expression");
        undoArrangement(true);
        for(size_t i=0;i<nuancedUp.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].startTick
                    ==nuancedUp[i].startTick
                &&midiClips[(size_t)multiClip].notes[i].velocity
                    ==nuancedUp[i].velocity,
                "velocity nuance Redo restores the same velocity deviations");
        undoArrangement(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        require(wiredPanel.clickActionForTest(21),
            "same JUCE humanisation settings can be reapplied from original notes");
        const auto nuancedRepeated=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<nuancedUp.size();++i)
            require(nuancedRepeated[i].velocity==nuancedUp[i].velocity
                &&nuancedRepeated[i].startTick==nuancedUp[i].startTick,
                "repeated humanisation uses reproducible non-random timing and dynamics");
        undoArrangement(false);
        // The new nuances combine with the existing velocity ramp, swung
        // timing, alternating direction, and the preserve-duration option.
        require(owner.midiEngine.replaceNotes(alternatingFixture),
            "restore three independent chord groups before nuanced combined test");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        const auto nuanceOriginal=midiClips[(size_t)multiClip].notes;
        wiredPanel.setStrumGapForTest(120);
        wiredPanel.setStrumSwingForTest(66);
        wiredPanel.setStrumHumanizeForTest(12);
        wiredPanel.setStrumDynamicsForTest(-18);
        wiredPanel.setStrumVelocityNuanceForTest(12);
        wiredPanel.setPreserveStrumLengthForTest(true);
        wiredPanel.setAlternateStrumDirectionForTest(true);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)nuanceOriginal.size();++i)
            inlineMidiSelectedNotes.insert(i);
        require(wiredPanel.clickActionForTest(22),
            "all five JUCE strum controls dispatch the combined MIDI operation");
        const auto nuanceCombined=midiClips[(size_t)multiClip].notes;
        require(nuanceCombined.size()==nuanceOriginal.size()
            &&hasStrumNote(nuanceCombined,240,71)
            &&hasStrumNote(nuanceCombined,1080,60)
            &&hasStrumNote(nuanceCombined,2880,71)
            &&hasStrumNote(nuanceCombined,1920,74),
            "combined velocity nuances preserve first chord voices and melody");
        for(const auto& edited:nuanceCombined){
            const auto original=std::find_if(nuanceOriginal.begin(),
                nuanceOriginal.end(),[&](const MidiEngine::NoteEvent& old){
                    return old.pitch==edited.pitch
                        &&old.channel==edited.channel
                        &&(old.pitch==74||old.startTick/960
                                ==edited.startTick/960);
                });
            require(original!=nuanceOriginal.end()
                &&edited.lengthTicks==original->lengthTicks
                &&edited.muted==original->muted
                &&edited.probability==original->probability
                &&edited.velocity>=1&&edited.velocity<=127,
                "combined strum preserves duration and bounds all velocity values");
        }
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==nuanceOriginal.size()
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,1080,71)
            &&hasStrumNote(midiClips[(size_t)multiClip].notes,2880,60),
            "all combined nuances Undo together in a single arrangement edit");
        // Reject unknown packets before mutating the MIDI engine.
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes.clear();
        for(int i=0;i<(int)nuanceOriginal.size();++i)
            inlineMidiSelectedNotes.insert(i);
        const int badNuancePacket=100000000+12*256+241;
        require(!inlineMidiExecuteAction(badNuancePacket,panelClipId,false)
            &&!inlineMidiExecuteAction(
                100000000+8*26*21*49*13*256,panelClipId,false)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,50,0,0,-1)
            &&!inlineMidiStrumChordsSelected(true,60,false,false,50,0,0,13),
            "engine refuses invalid velocity variations and packet offsets");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore original strum chord fixture after velocity nuance regression");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        wiredPanel.setStrumGapForTest(60);
        wiredPanel.setStrumSwingForTest(50);
        wiredPanel.setStrumHumanizeForTest(0);
        wiredPanel.setStrumDynamicsForTest(0);
        wiredPanel.setStrumVelocityNuanceForTest(0);
        wiredPanel.setPreserveStrumLengthForTest(false);
        wiredPanel.setAlternateStrumDirectionForTest(false);
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3,4};
        // Short notes: reject the entire operation, no partial note movement.
        auto tooShort=strumBefore;
        tooShort[3].lengthTicks=2*strumStep;
        require(owner.midiEngine.replaceNotes(tooShort),
            "load short chord for atomic strum rejection");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3};
        const auto beforeShort=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiStrumChordsSelected(true),
            "strum refuses notes shorter than the required stagger");
        const auto afterShort=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<beforeShort.size();++i)
            require(beforeShort[i].startTick==afterShort[i].startTick
                &&beforeShort[i].lengthTicks==afterShort[i].lengthTicks,
                "rejected short strum does not partially modify the clip");
        // A different note-on at the staggered instant must also prevent
        // conflicting note-ons in one MIDI channel.
        auto collision=strumBefore;
        auto held=strumBefore[1];
        held.startTick=240+strumStep;
        held.lengthTicks=240;
        collision.push_back(held);
        require(owner.midiEngine.replaceNotes(collision),
            "load unselected note-on collision fixture");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        inlineMidiSelectedClipId=panelClipId;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2,3};
        require(!inlineMidiStrumChordsSelected(true),
            "strum avoids creating duplicate MIDI note-ons");
        require(midiClips[(size_t)multiClip].notes[1].startTick==240,
            "collision rejection preserves synchronous original chord");
        require(owner.midiEngine.replaceNotes(strumBefore),
            "restore the original chord after strum tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        // Restore the identical original regression fixture, so all existing
        // velocity, accent and Arrangement tool tests remain meaningful.
        require(owner.midiEngine.replaceNotes(beforeDropFixture),
            "restore original MIDI fixture after voicing tests");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        // Linear velocity ramps use note start times, not selection order.
        // Simultaneous chord notes share the beginning value.
        inlineMidiClearSelection();
        const auto rampBefore=midiClips[(size_t)multiClip].notes;
        require(rampBefore.size()==3
            && rampBefore[0].startTick==rampBefore[1].startTick
            && rampBefore[2].startTick>rampBefore[1].startTick,
            "velocity ramp chord/time fixture");
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1,2};
        require(inlineMidiRampVelocitySelected(40,120),
            "crescendo menu action");
        const auto crescendo=midiClips[(size_t)multiClip].notes;
        require(crescendo[0].velocity==40 && crescendo[1].velocity==40
            && crescendo[2].velocity==120,
            "crescendo follows timeline and treats chord notes equally");
        for(size_t k=0;k<rampBefore.size();++k){
            const auto& oldNote=rampBefore[k];
            const auto& newNote=crescendo[k];
            require(oldNote.startTick==newNote.startTick
                && oldNote.lengthTicks==newNote.lengthTicks
                && oldNote.pitch==newNote.pitch
                && oldNote.channel==newNote.channel
                && oldNote.muted==newNote.muted
                && oldNote.probability==newNote.probability,
                "velocity ramp preserves all non-velocity MIDI properties");
        }
        undoArrangement(false);
        for(size_t k=0;k<rampBefore.size();++k)
            require(midiClips[(size_t)multiClip].notes[k].velocity
                ==rampBefore[k].velocity,
                "crescendo undo restores each velocity");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[0].velocity==40
            && midiClips[(size_t)multiClip].notes[2].velocity==120,
            "crescendo redo");
        // A two-note selection may leave the third note untouched.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,2};
        const auto beforeDim=midiClips[(size_t)multiClip].notes;
        require(inlineMidiRampVelocitySelected(110,30),
            "diminuendo menu action");
        const auto diminuendo=midiClips[(size_t)multiClip].notes;
        require(diminuendo[0].velocity==110
            && diminuendo[2].velocity==30
            && diminuendo[1].velocity==beforeDim[1].velocity,
            "diminuendo changes only selected notes");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].velocity==beforeDim[0].velocity
            && midiClips[(size_t)multiClip].notes[2].velocity==beforeDim[2].velocity,
            "diminuendo undo");
        // Validate all three velocity curves independently of the dialog UI.
        require(LibertyInlineVelocity::velocityAt(40,120,0.0,
            LibertyInlineVelocity::Curve::linear)==40
            &&LibertyInlineVelocity::velocityAt(40,120,1.0,
            LibertyInlineVelocity::Curve::linear)==120,
            "custom MIDI velocity curve endpoints");
        require(LibertyInlineVelocity::velocityAt(40,120,0.25,
            LibertyInlineVelocity::Curve::linear)==60
            &&LibertyInlineVelocity::velocityAt(40,120,0.25,
            LibertyInlineVelocity::Curve::exponential)==45
            &&LibertyInlineVelocity::velocityAt(40,120,0.25,
            LibertyInlineVelocity::Curve::sCurve)==53,
            "linear exponential and S velocity interpolation");
        // Create a four-note clip with a real midpoint, preserving the
        // engine's chronological order and never holding references across
        // Arrangement Undo/Redo (which restores clip vectors by value).
        const auto baseline=midiClips[(size_t)multiClip].notes;
        require(baseline.size()==3,"curve fixture has three notes");
        auto midpoint=baseline[2];
        midpoint.startTick=(baseline[0].startTick+baseline[2].startTick)/2;
        midpoint.pitch=72;
        auto fourNotes=baseline;
        fourNotes.push_back(midpoint);
        require(owner.midiEngine.replaceNotes(fourNotes),
            "custom curve intermediate MIDI note");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();
        clearArrangementHistory();
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,2,3};
        const auto originalCurveNotes=midiClips[(size_t)multiClip].notes;
        require(originalCurveNotes.size()==4
            && originalCurveNotes[2].startTick>originalCurveNotes[0].startTick
            && originalCurveNotes[3].startTick>originalCurveNotes[2].startTick,
            "custom curve notes in musical time order");
        require(inlineMidiRampVelocitySelected(40,120,
            LibertyInlineVelocity::Curve::exponential),
            "apply custom exponential curve");
        const auto curved=midiClips[(size_t)multiClip].notes;
        require(curved.size()==4 && curved[0].velocity==40
            && curved[2].velocity==60
            && curved[3].velocity==120
            && curved[1].velocity==originalCurveNotes[1].velocity,
            "exponential ramp preserves unselected chord note");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[2].velocity
            ==originalCurveNotes[2].velocity,
            "custom exponential curve undo");
        undoArrangement(true);
        require(midiClips[(size_t)multiClip].notes[2].velocity==curved[2].velocity,
            "custom exponential curve redo");
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,2,3};
        require(inlineMidiRampVelocitySelected(40,120,
            LibertyInlineVelocity::Curve::sCurve),
            "apply custom S curve");
        const auto smooth=midiClips[(size_t)multiClip].notes;
        require(smooth[0].velocity==40 && smooth[2].velocity==80
            && smooth[3].velocity==120,
            "custom S curve musical midpoint");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[2].velocity==curved[2].velocity,
            "custom S curve undo");
        // Construct the JUCE dialog with no modal loop or active changes.
        bool dialogApplied=false;
        LibertyInlineVelocity::DialogContent dialog(32,112,
            LibertyInlineVelocity::Curve::sCurve,
            [&](int,int,LibertyInlineVelocity::Curve,LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            });
        dialog.bindInputs();
        require(dialog.getWidth()==530 && dialog.getHeight()==846
            && !dialogApplied,"blue velocity window geometry and no side effects");
        require(dialog.hasVisibleNumberFields()
            && dialog.getNumChildComponents()>=5,
            "velocity window shows both editable numeric fields");
        LibertyInlineVelocity::DialogContent populated(40,120,
            LibertyInlineVelocity::Curve::exponential,
            [&](int,int,LibertyInlineVelocity::Curve,LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            },
            {{1920,77},{240,55},{1080,91}});
        populated.bindInputs();
        require(populated.getPreviewNoteCount()==3
            && populated.getPreviewOriginalVelocity(0)==55
            && populated.getPreviewOriginalVelocity(1)==91
            && populated.getPreviewOriginalVelocity(2)==77,
            "real velocity preview sorts notes by musical time");
        require(populated.getPreviewResultVelocity(0,40,120,
                LibertyInlineVelocity::Curve::exponential)==40
            &&populated.getPreviewResultVelocity(1,40,120,
                LibertyInlineVelocity::Curve::exponential)==60
            &&populated.getPreviewResultVelocity(2,40,120,
                LibertyInlineVelocity::Curve::exponential)==120
            && !dialogApplied,
            "real velocity preview computes correct note values without applying");
        require(populated.hasVisibleNumberFields(),
            "velocity preview retains numeric controls");
        // Real mouse-hit geometry, pointer drag and numeric fields must
        // produce an interactive PREVIEW without applying a MIDI edit.
        require(populated.getStartValue()==40&&populated.getEndValue()==120,
            "velocity endpoint initial numeric values");
        const auto leftHandle=populated.endpointPosition(0);
        const auto rightHandle=populated.endpointPosition(1);
        require(populated.endpointAt(leftHandle)==0
            &&populated.endpointAt(rightHandle)==1
            &&populated.endpointAt({300.0f,180.0f})==-1,
            "velocity graph endpoint hit testing");
        require(populated.beginEndpointDragAt(leftHandle)
            &&populated.dragEndpointTo(LibertyInlineVelocity::DialogContent::previewPlot().getY()),
            "dragging graph start endpoint updates velocity");
        require(populated.getStartValue()==127 && populated.getEndValue()==120
            && populated.getCurrentPreviewVelocity(0)==127
            && populated.getCurrentPreviewVelocity(2)==120,
            "start handle updates input and before-after curve preview");
        populated.dragEndpointTo(1500.0f);
        require(populated.getStartValue()==1,
            "velocity drag clamps to MIDI minimum");
        populated.endEndpointDrag();
        require(populated.beginEndpointDragAt(rightHandle)
            &&populated.dragEndpointTo(-500.0f)
            &&populated.getEndValue()==127,
            "end handle clamps to MIDI maximum");
        populated.endEndpointDrag();
        require(!populated.dragEndpointTo(340.0f)
            && !dialogApplied,
            "endpoint drag cannot apply MIDI after release");
        // Starting values follow the original phrase, averaging simultaneous
        // chord notes instead of relying on note insertion order.
        const auto fromPhrase=LibertyInlineVelocity::boundaryVelocities(
            {{1920,90},{240,55},{240,65},{1080,80},{1920,110}});
        require(fromPhrase.first==60&&fromPhrase.second==100,
            "curve dialog initialization averages starting and ending chords");
        require(LibertyInlineVelocity::boundaryVelocities({}).first==64
            &&LibertyInlineVelocity::boundaryVelocities({}).second==100,
            "empty MIDI selection retains safe default curve values");
        // Invert and reset update the graph/numeric controls, but never
        // fire the MIDI apply callback or mutate the active clip.
        require(populated.hasVisibleActionButtons()
            &&populated.getNumChildComponents()>=7,
            "velocity dialog has visible invert and reset actions");
        populated.restoreInitialSettings();
        require(populated.getStartValue()==40&&populated.getEndValue()==120
            &&populated.getCurrentPreviewVelocity(1)==60,
            "reset restores the initial exponential curve and endpoints");
        populated.invertEndpoints();
        require(populated.getStartValue()==120&&populated.getEndValue()==40
            &&populated.getCurrentPreviewVelocity(1)==100,
            "invert swaps velocities without changing the selected curve");
        populated.restoreInitialSettings();
        require(populated.getStartValue()==40&&populated.getEndValue()==120
            &&populated.getCurrentPreviewVelocity(1)==60
            && !dialogApplied,
            "reset returns to initial values without applying MIDI edits");
        // Relative curve mode preserves accents around a phrase envelope,
        // unlike absolute mode which overwrites each selected velocity.
        const std::vector<LibertyInlineVelocity::PreviewNote> expressive={
            {0,50},{0,80},{960,100},{1920,70}};
        const auto absolute=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute);
        const auto relative=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative);
        require(absolute.size()==4 && absolute[0]==80 && absolute[1]==80
            && absolute[2]==95 && absolute[3]==110,
            "absolute velocity curve replaces expressive accents");
        require(relative.size()==4 && relative[0]==65 && relative[1]==95
            && relative[2]==127 && relative[3]==110,
            "relative velocity curve retains local offsets from phrase envelope");
        const auto chordClamp=LibertyInlineVelocity::transformVelocities(
            {{0,70},{0,120},{960,90}},
            127,90,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative);
        require(chordClamp.size()==3 && chordClamp[0]==77
            && chordClamp[1]==127 && chordClamp[2]==90,
            "relative saturation preserves intervals between chord notes");
        populated.setMode(LibertyInlineVelocity::Mode::relative);
        require(populated.getMode()==LibertyInlineVelocity::Mode::relative
            &&populated.getCurrentPreviewVelocity(0)==40
            &&populated.getCurrentPreviewVelocity(2)==120
            &&!dialogApplied,
            "relative mode refreshes preview without applying MIDI notes");
        populated.restoreInitialSettings();
        require(populated.getMode()==LibertyInlineVelocity::Mode::absolute,
            "reset restores default absolute application mode");
        // Intensity blends the exact computed MIDI result, never the note
        // time/pitch. In relative mode a shared chord delta is scaled once.
        const auto zeroAbs=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,0);
        const auto zeroRel=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0);
        require(zeroAbs==std::vector<int>({50,80,100,70})
            &&zeroRel==zeroAbs,
            "zero intensity never edits selected velocities in either mode");
        const auto halfAbs=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,50);
        const auto halfRel=LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,50);
        require(halfAbs==std::vector<int>({65,80,97,90}),
            "half intensity blends absolute target with source velocity");
        require(halfRel==std::vector<int>({58,88,114,90})
            &&halfRel[1]-halfRel[0]==30,
            "half intensity relative preserves initial chord dynamics");
        require(LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,100)==absolute
            &&LibertyInlineVelocity::transformVelocities(
            expressive,80,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,100)==relative,
            "full intensity matches previous absolute and relative behavior");
        populated.setIntensity(0);
        require(populated.getIntensity()==0
            &&populated.getCurrentPreviewVelocity(0)==55
            &&populated.getCurrentPreviewVelocity(1)==91
            &&populated.getCurrentPreviewVelocity(2)==77
            &&!dialogApplied,
            "zero intensity preview shows exactly original notes");
        populated.setIntensity(50);
        require(populated.getIntensity()==50
            &&populated.getCurrentPreviewVelocity(1)==75
            &&!dialogApplied,
            "half intensity updates preview without applying changes");
        populated.restoreInitialSettings();
        require(populated.getIntensity()==100
            &&populated.getCurrentPreviewVelocity(1)==60
            &&!dialogApplied,
            "reset restores 100 percent and initial velocity curve");
        // Humanisation uses the same deterministic seed in preview and
        // Apply. A chord receives ONE offset, with saturation clamped for
        // the whole chord rather than independently on each MIDI note.
        const std::vector<LibertyInlineVelocity::PreviewNote> humanNotes={
            {0,60},{0,88},{960,70},{1920,93},{2880,57},{3840,75}};
        const auto unchanged=LibertyInlineVelocity::transformVelocities(
            humanNotes,60,100,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,0);
        const auto humanized=LibertyInlineVelocity::humanizeVelocities(
            humanNotes,unchanged,15,0x2345abcdU);
        require(humanized.size()==humanNotes.size()
            &&humanized[1]-humanized[0]==28,
            "humanisation preserves chord velocity differences");
        for(size_t i=0;i<humanNotes.size();++i){
            require(humanized[i]>=1&&humanized[i]<=127
                &&std::abs(humanized[i]-unchanged[i])<=15,
                "humanisation stays within specified range and MIDI limits");
        }
        require(LibertyInlineVelocity::humanizeVelocities(
            humanNotes,unchanged,15,0x2345abcdU)==humanized,
            "humanization with same seed is deterministic");
        require(LibertyInlineVelocity::humanizeVelocities(
            humanNotes,unchanged,0,0x2345abcdU)==unchanged,
            "zero humanization is exactly a no-op");
        const std::vector<LibertyInlineVelocity::PreviewNote> hotChord={
            {100,115},{100,125},{200,3}};
        const auto hotBase=std::vector<int>{115,125,3};
        const auto safeResult=LibertyInlineVelocity::humanizeVelocities(
            hotChord,hotBase,20,0x91b41d24U);
        require(safeResult[1]-safeResult[0]==10
            &&safeResult[0]>=1&&safeResult[1]<=127
            &&safeResult[2]>=1&&safeResult[2]<=127,
            "humanization avoids note-by-note chord saturation");
        populated.setIntensity(0);
        populated.setHumanization(12);
        require(populated.getHumanization()==12
            &&populated.getPreviewResultVelocity(1,40,120,
                LibertyInlineVelocity::Curve::exponential,
                LibertyInlineVelocity::Mode::absolute,0,12,
                populated.getVariationSeed())==populated.getCurrentPreviewVelocity(1),
            "live humanization preview uses exact shared computation");
        const auto seedBefore=populated.getVariationSeed();
        populated.rerollVariation();
        require(populated.getVariationSeed()!=seedBefore
            &&!dialogApplied,
            "reroll makes a new deterministic preview without MIDI commit");
        populated.restoreInitialSettings();
        require(populated.getHumanization()==0
            &&populated.getVariationSeed()==seedBefore
            &&populated.getIntensity()==100
            &&!dialogApplied,
            "reset returns humanization and random seed to original values");
        // Beat accents use the project meter and the clip's absolute
        // Arrangement position. Only strong beats are changed.
        const std::vector<LibertyInlineVelocity::PreviewNote> rhythm={
            {0,100},{0,120},{960,70},{1920,90},{2880,80},{3840,75}};
        const std::vector<int> rhythmBase={100,120,70,90,80,75};
        const auto accentFour=LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,4,4,960,0);
        require(accentFour==std::vector<int>({107,127,70,100,80,95}),
            "4/4 accents strengthen bar downbeat and secondary strong beat");
        require(accentFour[1]-accentFour[0]==20,
            "accent chord saturates as a group without flattening dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,0,4,4,960,0)==rhythmBase,
            "zero rhythmic accents leave MIDI exactly unchanged");
        const auto accentThree=LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,3,4,960,0);
        require(accentThree==std::vector<int>({107,127,70,90,100,75}),
            "3/4 accents apply at each measure beginning only");
        const auto sixEight=LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{1440,70},{2880,70}},
            {70,70,70,70},16,6,8,960,0);
        require(sixEight==std::vector<int>({86,70,78,86}),
            "6/8 secondary strong beat follows compound meter");
        const auto offsetAccent=LibertyInlineVelocity::accentVelocities(
            {{0,60},{2880,70}},{60,70},18,4,4,960,960);
        require(offsetAccent==std::vector<int>({60,88}),
            "clip offset anchors accents to project timeline");
        const auto clippedAccent=LibertyInlineVelocity::accentVelocities(
            {{0,125},{0,127},{1920,2}}, {125,127,2},
            20,4,4,960,0);
        require(clippedAccent==std::vector<int>({125,127,12}),
            "rhythmic accents preserve chord intervals at MIDI limit 127");
        using AP=LibertyInlineVelocity::AccentPattern;
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,4,4,960,0,AP::everyBeat)
                ==std::vector<int>({107,127,90,110,100,95}),
            "each beat accents all four quarter-note pulses");
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,4,4,960,0,AP::backbeat)
                ==std::vector<int>({100,120,90,90,100,75}),
            "backbeat accents beats two and four");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,60},{480,60},{1440,60},{2400,60},{3360,60}},
            {60,60,60,60,60},12,4,4,960,0,AP::offbeat)
                ==std::vector<int>({60,72,72,72,72}),
            "offbeat accents the middle of each quarter note");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{1440,70},{1920,70},{2880,70}},
            {70,70,70,70,70},10,6,8,960,0,AP::everyBeat)
                ==std::vector<int>({80,70,80,70,80}),
            "6/8 uses compound dotted-quarter beat groups");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{960,70},{1440,70},{1920,70},{2400,70}},
            {70,70,70,70,70,70},10,6,8,960,0,AP::offbeat)
                ==std::vector<int>({70,80,70,70,80,70}),
            "6/8 accents second eighth of each ternary group");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{1440,70},{2880,70},{4320,70}},
            {70,70,70,70},10,12,8,960,0,AP::backbeat)
                ==std::vector<int>({70,80,70,80}),
            "12/8 accents second and fourth dotted-quarter pulses");
        // Velocity reduction never applies on a chosen accent location.
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,4,4,960,0,AP::strongBeats,10)
                ==std::vector<int>({107,127,60,100,70,95}),
            "ghost notes soften weak beats and preserve chord dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,0,4,4,960,0,AP::strongBeats,10)
                ==std::vector<int>({100,120,60,90,70,75}),
            "ghost effect works independently of accent strength");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{1440,70},{2880,70}},
            {70,70,70,70},16,6,8,960,0,AP::strongBeats,10)
                ==std::vector<int>({86,60,78,86}),
            "ghost timing respects the compound 6/8 meter");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,5},{960,15}},
            {70,5,15},0,4,4,960,0,AP::strongBeats,20)
                ==std::vector<int>({70,1,11}),
            "ghost clamp preserves chord intervals at MIDI minimum");
        require(LibertyInlineVelocity::accentVelocities(
            rhythm,rhythmBase,20,4,4,960,0,AP::strongBeats,0)
                ==accentFour,
            "zero ghost level restores exact original accent behavior");
        // A human-performed phrase is not quantized: accent recognition
        // is measured against absolute musical ticks, wrapping across bars.
        const std::vector<LibertyInlineVelocity::PreviewNote> looseTiming={
            {3780,60},{60,60},{1830,70},{240,80}};
        const std::vector<int> looseVelocity={60,60,70,80};
        require(LibertyInlineVelocity::accentVelocities(
            looseTiming,looseVelocity,20,4,4,960,0,AP::strongBeats,12,10)
                ==std::vector<int>({80,80,80,68}),
            "10 percent tolerance recognizes early/late downbeats, and secondary accents");
        require(LibertyInlineVelocity::accentVelocities(
            looseTiming,looseVelocity,20,4,4,960,0,AP::strongBeats,12,0)
                ==std::vector<int>({48,48,58,68}),
            "zero tolerance retains the old strict note-to-grid behavior");
        require(LibertyInlineVelocity::accentVelocities(
            {{900,75},{1040,75},{1400,75}}, {75,75,75},
            16,4,4,960,0,AP::everyBeat,5,10)
                ==std::vector<int>({91,91,70}),
            "each-beat tolerance recognizes anticipation and delay");
        require(LibertyInlineVelocity::accentVelocities(
            {{420,60},{540,60},{690,60}}, {60,60,60},
            16,4,4,960,0,AP::offbeat,5,10)
                ==std::vector<int>({76,76,55}),
            "offbeat tolerance recognizes both sides of subdivision");
        require(LibertyInlineVelocity::accentVelocities(
            {{900,60},{1020,60},{3780,60}}, {60,60,60},
            16,4,4,960,0,AP::backbeat,5,10)
                ==std::vector<int>({76,76,55}),
            "backbeat tolerance never confuses next downbeat with last backbeat");
        require(LibertyInlineVelocity::accentVelocities(
            {{2740,60},{1320,60},{420,60}}, {60,60,60},
            20,6,8,960,0,AP::strongBeats,10,10)
                ==std::vector<int>({80,70,50}),
            "6/8 timing tolerance respects bar wrap and dotted-quarter pulse");
        const std::vector<LibertyInlineVelocity::PreviewNote> phrased={
            {0,60},{3840,70},{7680,80},{15360,90}};
        const std::vector<int> phrasedBase={60,70,80,90};
        require(LibertyInlineVelocity::accentVelocities(
            phrased,phrasedBase,16,4,4,960,0,AP::phrase2,8)
                ==std::vector<int>({76,62,96,106}),
            "two-bar phrases emphasize global first and third measures");
        require(LibertyInlineVelocity::accentVelocities(
            phrased,phrasedBase,16,4,4,960,0,AP::phrase4,8)
                ==std::vector<int>({76,62,72,106}),
            "four-bar phrases accent only first bar of each group");
        require(LibertyInlineVelocity::accentVelocities(
            phrased,phrasedBase,16,4,4,960,0,AP::phrase8,8)
                ==std::vector<int>({76,62,72,82}),
            "eight-bar phrases preserve the longer musical cycle");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,60},{3840,60}}, {60,60},16,4,4,960,3840,AP::phrase2,8)
                ==std::vector<int>({52,76}),
            "phrase accent starts on global bar 3 for shifted clips");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,64},{2880,64},{5760,64}}, {64,64,64},
            16,6,8,960,0,AP::phrase2,10)
                ==std::vector<int>({80,54,80}),
            "phrases honor compound 6/8 measure lengths");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{120,70},{241,70}}, {70,70,70},
            16,4,4,960,0,AP::phrase2,10,25,50,true)
                ==std::vector<int>({86,73,60}),
            "phrase onset uses the same progressive tolerance and ghost logic");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{6720,70},{14400,70},{15360,70}},
            {70,70,70,70},16,4,4,960,0,AP::pickup2,8)
                ==std::vector<int>({62,86,86,62}),
            "two-measure relance falls on final beat of each 4/4 phrase");
        require(LibertyInlineVelocity::accentVelocities(
            {{6720,70},{14400,70},{29760,70}},
            {70,70,70},16,4,4,960,0,AP::pickup4,8)
                ==std::vector<int>({62,86,86}),
            "four-measure relance respects whole musical phrase cycles");
        require(LibertyInlineVelocity::accentVelocities(
            {{14400,70},{29760,70}},
            {70,70},16,4,4,960,0,AP::pickup8,8)
                ==std::vector<int>({62,86}),
            "eight-measure relance waits for final pulse of bar eight");
        require(LibertyInlineVelocity::accentVelocities(
            {{2880,70},{6720,70}}, {70,70},
            16,4,4,960,3840,AP::pickup2,8)
                ==std::vector<int>({86,62}),
            "relances follow absolute project bar despite clip offset");
        require(LibertyInlineVelocity::accentVelocities(
            {{4320,70},{2880,70}}, {70,70},
            16,6,8,960,0,AP::pickup2,8)
                ==std::vector<int>({86,62}),
            "6/8 relance lands on the final dotted-quarter pulse");
        require(LibertyInlineVelocity::accentVelocities(
            {{6660,70},{6720,70},{6780,70},{7000,70}},
            {70,70,70,70},16,4,4,960,0,AP::pickup2,8,10)
                ==std::vector<int>({86,86,86,62}),
            "relance tolerance recognizes late and early human performance");
        require(LibertyInlineVelocity::accentVelocities(
            {{6600,70},{6720,70},{6840,70}}, {70,70,70},
            16,4,4,960,0,AP::pickup2,8,25,50,true,LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({74,86,74}),
            "relances share the existing smooth accent falloff");
        // Anticipated relances emphasize the last eighth, not the final
        // pulse. They do not quantize or move any recorded note.
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{6720,70},{7200,70},{14880,70},{15360,70}},
            {70,70,70,70,70},16,4,4,960,0,AP::earlyPickup2,8)
                ==std::vector<int>({62,62,86,86,62}),
            "anticipated two-bar relance lands on final eighth in 4/4");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,70},{14880,70},{30240,70}},
            {70,70,70},16,4,4,960,0,AP::earlyPickup4,8)
                ==std::vector<int>({62,86,86}),
            "anticipated four-bar relance follows phrase boundary");
        require(LibertyInlineVelocity::accentVelocities(
            {{14880,70},{30240,70}}, {70,70},
            16,4,4,960,0,AP::earlyPickup8,8)
                ==std::vector<int>({62,86}),
            "anticipated eight-bar relance respects eight-bar cycle");
        require(LibertyInlineVelocity::accentVelocities(
            {{2880,70},{3360,70}}, {70,70},
            16,4,4,960,3840,AP::earlyPickup2,8)
                ==std::vector<int>({62,86}),
            "anticipated relance keeps absolute position of shifted clip");
        require(LibertyInlineVelocity::accentVelocities(
            {{4320,70},{5280,70}}, {70,70},
            16,6,8,960,0,AP::earlyPickup2,8)
                ==std::vector<int>({62,86}),
            "compound 6/8 anticipation targets last actual eighth note");
        require(LibertyInlineVelocity::accentVelocities(
            {{7140,70},{7200,70},{7260,70},{7300,70}},
            {70,70,70,70},16,4,4,960,0,AP::earlyPickup2,8,10)
                ==std::vector<int>({86,86,86,62}),
            "early relance tolerance accepts live off-grid performance");
        require(LibertyInlineVelocity::accentVelocities(
            {{7080,70},{7200,70},{7320,70}}, {70,70,70},
            16,4,4,960,0,AP::earlyPickup2,8,25,50,true,
            LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({74,86,74}),
            "early relance supports progressive accents and ghost notes");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,80},{7200,110}}, {80,110},
            20,4,4,960,0,AP::earlyPickup2,8)
                ==std::vector<int>({97,127}),
            "early relance preserves chord dynamics while clamping");
        // Complete musical phrase unites the opening accent and eighth
        // pickup, retaining all earlier individual profiles unchanged.
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{6720,70},{7200,70},{7680,70},{14880,70},{15360,70}},
            {70,70,70,70,70,70},
            20,4,4,960,0,AP::fullPhrase2,8)
                ==std::vector<int>({90,62,80,90,80,90}),
            "two-bar complete phrase combines downbeat and half pickup");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{7200,70},{14880,70},{15360,70},{30240,70}},
            {70,70,70,70,70},
            20,4,4,960,0,AP::fullPhrase4,8)
                ==std::vector<int>({90,62,80,90,80}),
            "four-bar complete phrase keeps its own two accents");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{14880,70},{30240,70},{30720,70}},
            {70,70,70,70},
            20,4,4,960,0,AP::fullPhrase8,8)
                ==std::vector<int>({90,62,80,90}),
            "eight-bar complete phrase respects the project cycle");
        require(LibertyInlineVelocity::accentVelocities(
            {{3360,70},{3840,70}}, {70,70},
            20,4,4,960,3840,AP::fullPhrase2,8)
                ==std::vector<int>({80,90}),
            "full phrase matches the Arrangement offset exactly");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{5280,70},{5760,70}}, {70,70,70},
            20,6,8,960,0,AP::fullPhrase2,8)
                ==std::vector<int>({90,80,90}),
            "full phrase combines downbeat and final eighth in 6/8");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{7200,70},{7680,70}}, {70,70,70},
            0,4,4,960,0,AP::fullPhrase2,8)
                ==std::vector<int>({70,70,70}),
            "zero accent strength preserves ghost dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            {{7080,70},{7200,70},{7320,70}}, {70,70,70},
            20,4,4,960,0,AP::fullPhrase2,8,25,50,true,
            LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({71,80,71}),
            "combined pickup smoothly fades into note ghosts");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,90},{7200,120}}, {90,120},
            20,4,4,960,0,AP::fullPhrase2,8)
                ==std::vector<int>({97,127}),
            "combined pickup preserves relative chord dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{3840,70},{4800,70},{5760,70},
             {6720,70},{7200,70},{7680,70}},
            {70,70,70,70,70,70,70},20,4,4,960,0,AP::buildup2,8)
                ==std::vector<int>({62,74,78,82,86,90,62}),
            "2-bar rise increases all final-bar pulses before last eighth");
        require(LibertyInlineVelocity::accentVelocities(
            {{3840,70},{11520,70},{12480,70},{13440,70},
             {14400,70},{14880,70}},
            {70,70,70,70,70,70},20,4,4,960,0,AP::buildup4,8)
                ==std::vector<int>({62,74,78,82,86,90}),
            "4-bar rise starts on final measure only");
        require(LibertyInlineVelocity::accentVelocities(
            {{26880,70},{27840,70},{28800,70},{29760,70},{30240,70}},
            {70,70,70,70,70},20,4,4,960,0,AP::buildup8,8)
                ==std::vector<int>({74,78,82,86,90}),
            "8-bar rise keeps gradual pulse accents at cycle end");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{3360,70},{3840,70}},
            {70,70,70,70},20,4,4,960,3840,AP::buildup2,8)
                ==std::vector<int>({74,78,90,62}),
            "rising fill follows project bar despite shifted clip");
        require(LibertyInlineVelocity::accentVelocities(
            {{2880,70},{4320,70},{5280,70},{5760,70}},
            {70,70,70,70},18,6,8,960,0,AP::buildup2,8)
                ==std::vector<int>({76,82,88,62}),
            "6/8 rise uses dotted-quarter pulses and final eighth");
        require(LibertyInlineVelocity::accentVelocities(
            {{3780,70},{3840,70},{3900,70}},
            {70,70,70},20,4,4,960,0,AP::buildup2,8,10)
                ==std::vector<int>({74,74,74}),
            "humanized fill pulses remain recognized within tolerance");
        require(LibertyInlineVelocity::accentVelocities(
            {{3720,70},{3840,70},{3960,70}},
            {70,70,70},20,4,4,960,0,AP::buildup2,8,
            25,50,true,LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({68,74,68}),
            "progressive fill pulses smoothly fade into ghost notes");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,90},{7200,120}}, {90,120},
            20,4,4,960,0,AP::buildup2,8)
                ==std::vector<int>({97,127}),
            "fill peak preserves chord intervals when velocity clamps");
        require(LibertyInlineVelocity::accentVelocities(
            {{3840,70},{4800,70},{5760,70},{6720,70},{7200,70}},
            {70,70,70,70,70},0,4,4,960,0,AP::buildup2,8)
                ==std::vector<int>({70,70,70,70,70}),
            "zero amount leaves rising accent locations unchanged");
        // Complete phrase crescendo: increasing strength across ALL bars,
        // not only the last bar; the final eighth carries the peak.
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{1920,70},{2880,70},{3840,70},
             {4800,70},{5760,70},{6720,70},{7200,70},{7680,70}},
            {70,70,70,70,70,70,70,70,70,70},
            20,4,4,960,0,AP::longBuildup2,8)
                ==std::vector<int>({72,74,77,79,81,83,86,88,90,72}),
            "long two-bar crescendo gradually increases all beat accents");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{3840,70},{7680,70},{11520,70},{14400,70},
             {14880,70},{15360,70}},
            {70,70,70,70,70,70,70},20,4,4,960,0,AP::longBuildup4,8)
                ==std::vector<int>({71,76,81,85,89,90,71}),
            "long four-bar crescendo follows 16 pulses per musical phrase");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{15360,70},{29760,70},{30240,70},{30720,70}},
            {70,70,70,70,70},20,4,4,960,0,AP::longBuildup8,8)
                ==std::vector<int>({71,80,89,90,71}),
            "long eight-bar crescendo retains cycle-wide velocity dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{3360,70},{3840,70}},
            {70,70,70,70},20,4,4,960,3840,AP::longBuildup2,8)
                ==std::vector<int>({81,83,90,72}),
            "long crescendo follows absolute Arrangement bar after clip move");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{1440,70},{2880,70},{4320,70},{5280,70},{5760,70}},
            {70,70,70,70,70,70},18,6,8,960,0,AP::longBuildup2,8)
                ==std::vector<int>({74,77,81,84,88,74}),
            "long crescendo follows dotted-quarter pulses in compound 6/8");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{960,70},{7200,70}},
            {70,70,70,70},20,4,4,960,0,AP::longBuildup2,8)
                ==std::vector<int>({72,62,74,90}),
            "long crescendo leaves offbeat ghost notes unaffected");
        require(LibertyInlineVelocity::accentVelocities(
            {{-1,70},{0,70}}, {70,70},
            20,4,4,960,0,AP::longBuildup2,8)
                ==std::vector<int>({70,72}),
            "negative time note is unchanged while valid phrase is accented");
        require(LibertyInlineVelocity::accentVelocities(
            {{-120,70},{0,70},{120,70}}, {70,70,70},
            20,4,4,960,0,AP::longBuildup2,
            8,25,50,true,LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({70,72,67}),
            "smooth long crescendo works with progressive recognition");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,90},{7200,120}}, {90,120},
            20,4,4,960,0,AP::longBuildup2,8)
                ==std::vector<int>({97,127}),
            "long crescendo preserves chord offsets within MIDI limits");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{7200,70}}, {70,70,70},
            0,4,4,960,0,AP::longBuildup2,8)
                ==std::vector<int>({70,70,70}),
            "long crescendo at zero strength never shifts note dynamics");
        // Full-phrase decrescendo keeps a strong opening and reduces each
        // subsequent pulse, with a quiet last eighth before the next phrase.
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{1920,70},{2880,70},{3840,70},
             {4800,70},{5760,70},{6720,70},{7200,70},{7680,70}},
            {70,70,70,70,70,70,70,70,70,70},
            20,4,4,960,0,AP::longFade2,8)
                ==std::vector<int>({90,88,85,83,80,78,75,73,72,90}),
            "two-bar descending accent envelope follows eight beats");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{3840,70},{7680,70},{11520,70},{14400,70},
             {14880,70},{15360,70}},
            {70,70,70,70,70,70,70},20,4,4,960,0,AP::longFade4,8)
                ==std::vector<int>({90,85,80,75,71,71,90}),
            "four-bar descending accent envelope follows sixteen beats");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{15360,70},{29760,70},{30240,70},{30720,70}},
            {70,70,70,70,70},20,4,4,960,0,AP::longFade8,8)
                ==std::vector<int>({90,80,71,71,90}),
            "eight-bar descending envelope follows thirty-two beats");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{3360,70},{3840,70}},
            {70,70,70,70},20,4,4,960,3840,AP::longFade2,8)
                ==std::vector<int>({80,78,72,90}),
            "descending envelope follows global phase of shifted clips");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{1440,70},{2880,70},{4320,70},{5280,70},{5760,70}},
            {70,70,70,70,70,70},18,6,8,960,0,AP::longFade2,8)
                ==std::vector<int>({88,84,79,75,74,88}),
            "compound 6/8 decrescendo follows dotted-quarter pulses");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{960,70},{7200,70}},
            {70,70,70,70},20,4,4,960,0,AP::longFade2,8)
                ==std::vector<int>({90,62,88,72}),
            "decrescendo still respects notes outside the rhythm grid");
        require(LibertyInlineVelocity::accentVelocities(
            {{-1,70},{0,70}}, {70,70},
            20,4,4,960,0,AP::longFade2,8)
                ==std::vector<int>({70,90}),
            "negative-time note remains untouched by long decrescendo");
        require(LibertyInlineVelocity::accentVelocities(
            {{7200,90},{7200,120}}, {90,120},
            20,4,4,960,0,AP::longFade2,8)
                ==std::vector<int>({92,122}),
            "decrescendo preserves simultaneous chord-note intervals");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{7200,70}}, {70,70,70},
            0,4,4,960,0,AP::longFade2,8)
                ==std::vector<int>({70,70,70}),
            "decrescendo at zero strength cannot alter MIDI dynamics");
        // Symmetrical expressive arcs: rise to middle, then soften
        // continuously toward last eighth and next phrase onset.
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{1920,70},{2880,70},{3840,70},
             {4800,70},{5760,70},{6720,70},{7200,70},{7680,70}},
            {70,70,70,70,70,70,70,70,70,70},
            20,4,4,960,0,AP::arc2,8)
                ==std::vector<int>({70,75,80,85,90,85,80,75,70,70}),
            "two-bar dynamic arc peaks exactly halfway through the phrase");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{3840,70},{7680,70},{11520,70},{14400,70},
             {14880,70},{15360,70}},
            {70,70,70,70,70,70,70},20,4,4,960,0,AP::arc4,8)
                ==std::vector<int>({70,80,90,80,73,70,70}),
            "four-bar dynamic arc emphasizes the middle of four measures");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{7680,70},{15360,70},{23040,70},{29760,70},
             {30240,70},{30720,70}},
            {70,70,70,70,70,70,70},20,4,4,960,0,AP::arc8,8)
                ==std::vector<int>({70,80,90,80,71,70,70}),
            "eight-bar dynamic arc rises and falls across the whole cycle");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{3360,70},{3840,70}},
            {70,70,70,70},20,4,4,960,3840,AP::arc2,8)
                ==std::vector<int>({90,85,70,70}),
            "moved clips preserve the project-aligned middle accent");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{1440,70},{2880,70},{4320,70},{5280,70},{5760,70}},
            {70,70,70,70,70,70},20,6,8,960,0,AP::arc2,8)
                ==std::vector<int>({70,80,90,80,70,70}),
            "6/8 dynamic arc peaks at its dotted-quarter middle");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{960,70},{7200,70}},
            {70,70,70,70},20,4,4,960,0,AP::arc2,8)
                ==std::vector<int>({70,62,75,70}),
            "arc retains ghost notes only outside recognized pulses");
        require(LibertyInlineVelocity::accentVelocities(
            {{3720,70},{3840,70},{3960,70}}, {70,70,70},
            20,4,4,960,0,AP::arc2,8,25,50,true,
            LibertyInlineVelocity::Curve::linear)
                ==std::vector<int>({76,90,76}),
            "arc accents share existing progressive tolerance falloff");
        require(LibertyInlineVelocity::accentVelocities(
            {{3840,90},{3840,120}}, {90,120},
            20,4,4,960,0,AP::arc2,8)
                ==std::vector<int>({97,127}),
            "arc preserves chord velocity intervals at MIDI limit");
        require(LibertyInlineVelocity::accentVelocities(
            {{-1,70},{0,70}}, {70,70},
            20,4,4,960,0,AP::arc2,8)
                ==std::vector<int>({70,70}),
            "arc does not modify notes with invalid negative positions");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{960,70},{3840,70}}, {70,70,70},
            0,4,4,960,0,AP::arc2,8)
                ==std::vector<int>({70,70,70}),
            "arc at zero strength leaves existing velocities unchanged");
        // Musical swing changes the target grid for simple-meter offbeats only.
        require(LibertyInlineVelocity::accentVelocities(
            {{480,60},{720,70},{1680,80},{1680,100}},
            {60,70,80,100},12,4,4,960,0,AP::offbeat,8,0,75)
                ==std::vector<int>({52,82,92,112}),
            "75 percent swing accents late offbeats and leaves chord nuances");
        require(LibertyInlineVelocity::accentVelocities(
            {{480,60},{720,70},{1680,80},{1680,100}},
            {60,70,80,100},12,4,4,960,0,AP::offbeat,8,0,50)
                ==std::vector<int>({72,62,72,92}),
            "50 percent straight groove keeps existing offbeat behavior");
        require(LibertyInlineVelocity::accentVelocities(
            {{650,70},{800,70},{480,70}}, {70,70,70},
            12,4,4,960,0,AP::offbeat,8,10,75)
                ==std::vector<int>({82,82,62}),
            "swing and tolerance recognize humanized late offbeats");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{480,70},{720,70}}, {70,70,70},
            16,6,8,960,0,AP::offbeat,10,0,75)
                ==std::vector<int>({60,86,60}),
            "compound 6/8 offbeats remain unchanged by swing");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{720,70}}, {70,70},
            10,4,4,960,720,AP::offbeat,0,0,75)
                ==std::vector<int>({80,70}),
            "swing recognition uses absolute Arrangement clip offset");
        require(LibertyInlineVelocity::accentVelocities(
            {{480,70},{720,70}}, {70,70},
            12,4,4,960,0,AP::strongBeats,8,0,75)
                ==LibertyInlineVelocity::accentVelocities(
            {{480,70},{720,70}}, {70,70},
            12,4,4,960,0,AP::strongBeats,8,0,50),
            "strong-beat profile is independent of swing control");
        // Progressive accent falloff is a strictly opt-in interpolation
        // between an exact accent and the adjacent ghost-note level.
        const auto smoothNotes=std::vector<LibertyInlineVelocity::PreviewNote>{
            {0,80},{120,80},{240,80},{241,80},{960,80}};
        const auto smoothValues=std::vector<int>{80,80,80,80,80};
        require(LibertyInlineVelocity::accentVelocities(
            smoothNotes,smoothValues,20,4,4,960,0,AP::everyBeat,
            10,25,50,true)==std::vector<int>({100,85,70,70,100}),
            "progressive accents fade naturally into ghost dynamics");
        require(LibertyInlineVelocity::accentVelocities(
            smoothNotes,smoothValues,20,4,4,960,0,AP::everyBeat,
            10,25,50,false)==std::vector<int>({100,100,100,70,100}),
            "disabled progressive mode preserves strict accent levels");
        require(LibertyInlineVelocity::accentVelocities(
            {{120,60},{120,80},{240,126}},
            {60,80,126},20,4,4,960,0,AP::everyBeat,10,25,50,true)
                ==std::vector<int>({65,85,116}),
            "progressive mode preserves chord dynamics and MIDI bounds");
        require(LibertyInlineVelocity::accentVelocities(
            {{720,70},{768,70},{816,70}}, {70,70,70},
            20,4,4,960,0,AP::offbeat,10,10,75,true)
                ==std::vector<int>({90,75,60}),
            "swing and progressive accents share accurate proximity");
        require(LibertyInlineVelocity::accentVelocities(
            {{0,70},{120,70}}, {70,70},
            20,4,4,960,0,AP::everyBeat,10,0,50,true)
                ==std::vector<int>({90,60}),
            "zero tolerance preserves original exact-grid behavior");
        using FC=LibertyInlineVelocity::Curve;
        const std::vector<LibertyInlineVelocity::PreviewNote> falloffNotes={
            {60,80},{120,80},{180,80},{240,80}};
        const std::vector<int> falloffBase={80,80,80,80};
        require(LibertyInlineVelocity::accentVelocities(
            falloffNotes,falloffBase,20,4,4,960,0,AP::everyBeat,10,
            25,50,true,FC::linear)==std::vector<int>({93,85,77,70}),
            "linear falloff exactly preserves previously validated behavior");
        require(LibertyInlineVelocity::accentVelocities(
            falloffNotes,falloffBase,20,4,4,960,0,AP::everyBeat,10,
            25,50,true,FC::exponential)==std::vector<int>({87,77,72,70}),
            "exponential falloff uses squared rhythmic proximity");
        require(LibertyInlineVelocity::accentVelocities(
            falloffNotes,falloffBase,20,4,4,960,0,AP::everyBeat,10,
            25,50,true,FC::sCurve)==std::vector<int>({95,85,75,70}),
            "S falloff smoothly preserves boundary velocities");
        require(LibertyInlineVelocity::accentVelocities(
            falloffNotes,falloffBase,20,4,4,960,0,AP::everyBeat,10,
            25,50,false,FC::sCurve)==std::vector<int>({100,100,100,100}),
            "curve setting never alters MIDI when progressive mode is off");
        populated.setIntensity(0);
        populated.setHumanization(0);
        populated.setAccents(14);
        require(populated.getAccents()==14
            &&populated.getCurrentPreviewVelocity(0)==55
            &&!dialogApplied,
            "accent preview handles offbeat notes without MIDI commit");
        populated.restoreInitialSettings();
        require(populated.getAccents()==0
            &&populated.getHumanization()==0
            &&!dialogApplied,
            "reset removes preview rhythm accents");
        // Visual rhythm grid stays anchored to project meter and clip
        // offset, including exact swung subdivisions.
        const auto guides=LibertyInlineVelocity::rhythmicAccentGuide;
        const auto straightGuide=guides(0,3840,4,4,960,0,
            AP::everyBeat,50);
        require(straightGuide.size()==5
            &&straightGuide[0].localTick==0
            &&straightGuide[1].localTick==960
            &&straightGuide[4].localTick==3840,
            "every-beat preview landmarks follow the project grid");
        const auto swungGuide=guides(0,2880,4,4,960,0,
            AP::offbeat,75);
        require(swungGuide.size()==3
            &&swungGuide[0].localTick==720
            &&swungGuide[1].localTick==1680
            &&swungGuide[2].localTick==2640,
            "offbeat landmarks follow 75 percent swing");
        const auto compoundGuide=guides(0,2880,6,8,960,0,
            AP::offbeat,75);
        require(compoundGuide.size()==2
            &&compoundGuide[0].localTick==480
            &&compoundGuide[1].localTick==1920,
            "6/8 guide remains anchored to eighth-note groupings");
        const auto strongOffsetGuide=guides(0,2880,4,4,960,960,
            AP::strongBeats,50);
        require(strongOffsetGuide.size()==2
            &&strongOffsetGuide[0].localTick==960
            &&!strongOffsetGuide[0].primary
            &&strongOffsetGuide[1].localTick==2880
            &&strongOffsetGuide[1].primary,
            "preview respects Arrangement offset and secondary beats");
        const auto twoBarGuide=guides(0,15360,4,4,960,0,
            AP::phrase2,50);
        require(twoBarGuide.size()==3
            &&twoBarGuide[0].localTick==0
            &&twoBarGuide[1].localTick==7680
            &&twoBarGuide[2].localTick==15360,
            "two-bar guide displays only global phrase onsets");
        const auto fourBarGuide=guides(0,30720,4,4,960,0,
            AP::phrase4,50);
        require(fourBarGuide.size()==3
            &&fourBarGuide[0].localTick==0
            &&fourBarGuide[1].localTick==15360
            &&fourBarGuide[2].localTick==30720,
            "four-bar guide follows whole phrases without shifting notes");
        const auto eightBarGuide=guides(0,61440,4,4,960,0,
            AP::phrase8,50);
        require(eightBarGuide.size()==3
            &&eightBarGuide[1].localTick==30720
            &&eightBarGuide[2].localTick==61440,
            "eight-bar accents are correctly repeated in preview");
        const auto phraseOffsetGuide=guides(0,7680,4,4,960,3840,
            AP::phrase2,50);
        require(phraseOffsetGuide.size()==1
            &&phraseOffsetGuide[0].localTick==3840,
            "phrase guide aligns with a shifted clip in Arrangement");
        const auto longPhraseGuide=guides(0,3840000,4,4,960,0,
            AP::phrase8,50);
        require(!longPhraseGuide.empty()
            &&longPhraseGuide.size()<=160
            &&longPhraseGuide[0].localTick==0,
            "long selections keep bounded guides at phrase starts");
        for(const auto& mark:longPhraseGuide)
            require(mark.localTick%30720==0,
                "long-selection sampling never skips the phrase phase");
        const auto pickupGuide2=guides(0,15360,4,4,960,0,
            AP::pickup2,50);
        require(pickupGuide2.size()==2
            &&pickupGuide2[0].localTick==6720
            &&pickupGuide2[1].localTick==14400,
            "two-bar relance guide marks only each final beat");
        const auto pickupGuide4=guides(0,30720,4,4,960,0,
            AP::pickup4,50);
        require(pickupGuide4.size()==2
            &&pickupGuide4[0].localTick==14400
            &&pickupGuide4[1].localTick==29760,
            "four-bar relance guide follows global measure positions");
        const auto pickupGuide8=guides(0,61440,4,4,960,0,
            AP::pickup8,50);
        require(pickupGuide8.size()==2
            &&pickupGuide8[0].localTick==29760
            &&pickupGuide8[1].localTick==60480,
            "eight-bar relance guide repeats in subsequent phrases");
        const auto pickupGuide6=guides(0,8640,6,8,960,0,
            AP::pickup2,50);
        require(pickupGuide6.size()==1
            &&pickupGuide6[0].localTick==4320,
            "6/8 preview uses dotted-quarter relance pulse");
        const auto pickupOffset=guides(0,7680,4,4,960,3840,
            AP::pickup2,50);
        require(pickupOffset.size()==1
            &&pickupOffset[0].localTick==2880,
            "clip-offset guide matches relance computation");
        const auto pickupLong=guides(0,3840000,4,4,960,0,
            AP::pickup8,50);
        require(!pickupLong.empty()&&pickupLong.size()<=160,
            "long phrases keep relance preview markers bounded");
        for(const auto& mark:pickupLong)
            require((mark.localTick-29760)%30720==0,
                "sampled relance markers preserve their project phase");
        const auto earlyGuide2=guides(0,15360,4,4,960,0,
            AP::earlyPickup2,50);
        require(earlyGuide2.size()==2
            &&earlyGuide2[0].localTick==7200
            &&earlyGuide2[1].localTick==14880,
            "anticipated two-bar guide marks final eighth positions");
        const auto earlyGuide4=guides(0,30720,4,4,960,0,
            AP::earlyPickup4,50);
        require(earlyGuide4.size()==2
            &&earlyGuide4[0].localTick==14880
            &&earlyGuide4[1].localTick==30240,
            "four-bar anticipated accents appear in preview");
        const auto earlyGuide8=guides(0,61440,4,4,960,0,
            AP::earlyPickup8,50);
        require(earlyGuide8.size()==2
            &&earlyGuide8[0].localTick==30240
            &&earlyGuide8[1].localTick==60960,
            "eight-bar anticipated accents appear in preview");
        const auto earlyGuideCompound=guides(0,8640,6,8,960,0,
            AP::earlyPickup2,50);
        require(earlyGuideCompound.size()==1
            &&earlyGuideCompound[0].localTick==5280,
            "6/8 guide uses its final eighth, not the dotted-quarter pulse");
        const auto earlyGuideOffset=guides(0,7680,4,4,960,3840,
            AP::earlyPickup2,50);
        require(earlyGuideOffset.size()==1
            &&earlyGuideOffset[0].localTick==3360,
            "early preview is aligned with shifted Arrangement clips");
        const auto longEarly=guides(0,3840000,4,4,960,0,
            AP::earlyPickup8,50);
        require(!longEarly.empty()&&longEarly.size()<=160,
            "early relance guides stay bounded for long MIDI selections");
        for(const auto& mark:longEarly)
            require((mark.localTick-30240)%30720==0,
                "sampling preserves last-eighth phase");
        const auto complete2=guides(0,15360,4,4,960,0,
            AP::fullPhrase2,50);
        require(complete2.size()==5
            &&complete2[0].localTick==0&&complete2[0].primary
            &&complete2[1].localTick==7200&&!complete2[1].primary
            &&complete2[2].localTick==7680&&complete2[2].primary
            &&complete2[3].localTick==14880&&!complete2[3].primary
            &&complete2[4].localTick==15360&&complete2[4].primary,
            "complete phrase guide distinguishes main and pickup accents");
        const auto complete4=guides(0,30720,4,4,960,0,
            AP::fullPhrase4,50);
        require(complete4.size()==5
            &&complete4[1].localTick==14880&&!complete4[1].primary
            &&complete4[2].localTick==15360&&complete4[2].primary
            &&complete4[3].localTick==30240&&!complete4[3].primary,
            "four-bar complete phrase uses correct accent locations");
        const auto complete6=guides(0,5760,6,8,960,0,
            AP::fullPhrase2,50);
        require(complete6.size()==3
            &&complete6[1].localTick==5280&&!complete6[1].primary,
            "compound meter displays both types of complete-phrase accent");
        const auto completeOffset=guides(0,7680,4,4,960,3840,
            AP::fullPhrase2,50);
        require(completeOffset.size()==2
            &&completeOffset[0].localTick==3360&&!completeOffset[0].primary
            &&completeOffset[1].localTick==3840&&completeOffset[1].primary,
            "combined phrase preview honors the clip offset");
        const auto completeLong=guides(0,3840000,4,4,960,0,
            AP::fullPhrase8,50);
        require(!completeLong.empty()&&completeLong.size()<=160,
            "complete phrase preview stays bounded on long selections");
        for(const auto& mark:completeLong)
            require((mark.primary&&mark.localTick%30720==0)
                ||(!mark.primary&&(mark.localTick-30240)%30720==0),
                "combined guide never drifts off project measures");
        const auto riseGuide2=guides(0,7680,4,4,960,0,
            AP::buildup2,50);
        require(riseGuide2.size()==5
            &&riseGuide2[0].localTick==3840&&!riseGuide2[0].primary
            &&riseGuide2[1].localTick==4800&&!riseGuide2[1].primary
            &&riseGuide2[2].localTick==5760&&!riseGuide2[2].primary
            &&riseGuide2[3].localTick==6720&&!riseGuide2[3].primary
            &&riseGuide2[4].localTick==7200&&riseGuide2[4].primary,
            "buildup guide shows each beat and the final eighth");
        const auto riseGuide4=guides(0,15360,4,4,960,0,
            AP::buildup4,50);
        require(riseGuide4.size()==5
            &&riseGuide4[0].localTick==11520
            &&riseGuide4[4].localTick==14880&&riseGuide4[4].primary,
            "four-measure buildup uses only final bar markers");
        const auto riseGuide8=guides(0,30720,4,4,960,0,
            AP::buildup8,50);
        require(riseGuide8.size()==5
            &&riseGuide8[0].localTick==26880
            &&riseGuide8[4].localTick==30240&&riseGuide8[4].primary,
            "eight-measure buildup retains exact last-eighth target");
        const auto riseGuideCompound=guides(0,5760,6,8,960,0,
            AP::buildup2,50);
        require(riseGuideCompound.size()==3
            &&riseGuideCompound[0].localTick==2880
            &&riseGuideCompound[1].localTick==4320
            &&riseGuideCompound[2].localTick==5280,
            "6/8 buildup draws two dotted-quarter beats and last eighth");
        const auto riseGuideOffset=guides(0,3840,4,4,960,3840,
            AP::buildup2,50);
        require(riseGuideOffset.size()==5
            &&riseGuideOffset[0].localTick==0
            &&riseGuideOffset[4].localTick==3360,
            "preview rise remains anchored to moved Arrangement clip");
        const auto riseGuideLong=guides(0,3840000,4,4,960,0,
            AP::buildup8,50);
        require(!riseGuideLong.empty()&&riseGuideLong.size()<=160,
            "long buildup previews cap rendered marker count");
        for(const auto& marker:riseGuideLong)
            require((marker.localTick%30720)>=26880
                &&(marker.localTick%30720)<=30240,
                "sampled buildup markers never leave final phrase bar");
        const auto longRise2=guides(0,7680,4,4,960,0,
            AP::longBuildup2,50);
        require(longRise2.size()==10
            &&longRise2[0].localTick==0&&!longRise2[0].primary
            &&longRise2[4].localTick==3840&&!longRise2[4].primary
            &&longRise2[8].localTick==7200&&longRise2[8].primary
            &&longRise2[9].localTick==7680&&!longRise2[9].primary,
            "two-bar crescendo guide spans full cycle and final eighth");
        const auto longRise4=guides(0,15360,4,4,960,0,
            AP::longBuildup4,50);
        require(longRise4.size()==18
            &&longRise4[0].localTick==0
            &&longRise4[16].localTick==14880&&longRise4[16].primary
            &&longRise4[17].localTick==15360,
            "four-bar crescendo preview renders complete 16-beat phrase");
        const auto longRise8=guides(0,30720,4,4,960,0,
            AP::longBuildup8,50);
        require(longRise8.size()==34
            &&longRise8[32].localTick==30240&&longRise8[32].primary
            &&longRise8[33].localTick==30720,
            "eight-bar crescendo guide handles 32 pulses plus last eighth");
        const auto longRiseCompound=guides(0,5760,6,8,960,0,
            AP::longBuildup2,50);
        require(longRiseCompound.size()==6
            &&longRiseCompound[0].localTick==0
            &&longRiseCompound[3].localTick==4320
            &&longRiseCompound[4].localTick==5280
            &&longRiseCompound[5].localTick==5760,
            "compound 6/8 long crescendo uses the right last-eighth marker");
        const auto longRiseShifted=guides(0,3840,4,4,960,3840,
            AP::longBuildup2,50);
        require(longRiseShifted.size()==6
            &&longRiseShifted[0].localTick==0
            &&longRiseShifted[4].localTick==3360
            &&longRiseShifted[5].localTick==3840,
            "long crescendo guide tracks shifted Arrangement clips");
        const auto longRiseMany=guides(0,3840000,4,4,960,0,
            AP::longBuildup8,50);
        require(!longRiseMany.empty()&&longRiseMany.size()<=160,
            "very long crescendo selection limits visible markers");
        for(const auto& mark:longRiseMany)
            require((mark.localTick%960==0)
                ||(mark.primary&&mark.localTick%30720==30240),
                "sampled crescendo guide stays aligned to the project grid");
        const auto fadeGuide2=guides(0,7680,4,4,960,0,
            AP::longFade2,50);
        require(fadeGuide2.size()==10
            &&fadeGuide2[0].localTick==0&&fadeGuide2[0].primary
            &&fadeGuide2[8].localTick==7200&&!fadeGuide2[8].primary
            &&fadeGuide2[9].localTick==7680&&fadeGuide2[9].primary,
            "descending preview highlights only first pulses of phrases");
        const auto fadeGuide4=guides(0,15360,4,4,960,0,
            AP::longFade4,50);
        require(fadeGuide4.size()==18
            &&fadeGuide4[0].primary
            &&fadeGuide4[16].localTick==14880
            &&!fadeGuide4[16].primary
            &&fadeGuide4[17].primary,
            "four-bar descending guide follows correct measure starts");
        const auto fadeGuide8=guides(0,30720,4,4,960,0,
            AP::longFade8,50);
        require(fadeGuide8.size()==34
            &&fadeGuide8[0].primary
            &&fadeGuide8[32].localTick==30240
            &&!fadeGuide8[32].primary
            &&fadeGuide8[33].primary,
            "eight-bar descending guide follows its exact cycle");
        const auto fadeOffset=guides(0,3840,4,4,960,3840,
            AP::longFade2,50);
        require(fadeOffset.size()==6
            &&fadeOffset[0].localTick==0&&!fadeOffset[0].primary
            &&fadeOffset[5].localTick==3840&&fadeOffset[5].primary,
            "clip offset preserves live decrescendo preview phase");
        const auto fadeMany=guides(0,3840000,4,4,960,0,
            AP::longFade8,50);
        require(!fadeMany.empty()&&fadeMany.size()<=160,
            "long descending phrases keep preview markers bounded");
        for(const auto& mark:fadeMany)
            if(mark.primary)require(mark.localTick%30720==0,
                "decrescendo bright accent guides stay on global downbeats");
        const auto arcGuide2=guides(0,7680,4,4,960,0,
            AP::arc2,50);
        require(arcGuide2.size()==10
            &&arcGuide2[0].localTick==0&&!arcGuide2[0].primary
            &&arcGuide2[4].localTick==3840&&arcGuide2[4].primary
            &&arcGuide2[8].localTick==7200&&!arcGuide2[8].primary
            &&arcGuide2[9].localTick==7680&&!arcGuide2[9].primary,
            "two-bar arc preview marks only its central velocity peak");
        const auto arcGuide4=guides(0,15360,4,4,960,0,
            AP::arc4,50);
        require(arcGuide4.size()==18
            &&arcGuide4[8].localTick==7680&&arcGuide4[8].primary
            &&!arcGuide4[0].primary&&!arcGuide4[17].primary,
            "four-bar arc guide follows full musical arc");
        const auto arcGuide8=guides(0,30720,4,4,960,0,
            AP::arc8,50);
        require(arcGuide8.size()==34
            &&arcGuide8[16].localTick==15360&&arcGuide8[16].primary
            &&!arcGuide8[0].primary&&!arcGuide8[33].primary,
            "eight-bar arc guide highlights the correct central pulse");
        const auto arcCompound=guides(0,5760,6,8,960,0,
            AP::arc2,50);
        require(arcCompound.size()==6
            &&arcCompound[2].localTick==2880&&arcCompound[2].primary
            &&arcCompound[4].localTick==5280&&!arcCompound[4].primary,
            "compound 6/8 uses dotted-quarter arc and final eighth");
        const auto arcShifted=guides(0,3840,4,4,960,3840,
            AP::arc2,50);
        require(arcShifted.size()==6
            &&arcShifted[0].localTick==0&&arcShifted[0].primary
            &&arcShifted[4].localTick==3360&&!arcShifted[4].primary,
            "arc preview keeps global phase after clip reposition");
        const auto arcMany=guides(0,3840000,4,4,960,0,
            AP::arc8,50);
        require(!arcMany.empty()&&arcMany.size()<=160,
            "large arc previews remain capped at 160 note markers");
        for(const auto& mark:arcMany)
            if(mark.primary)
                require(mark.localTick%30720==15360,
                    "sampled arc highlights only project-aligned midpoint");
        require(guides(0,0,4,4,960,0,AP::everyBeat,50).empty(),
            "empty selection cannot introduce guide markers");
        require(guides(0,std::numeric_limits<std::int64_t>::max(),
            4,4,960,960,AP::everyBeat,50).empty(),
            "invalid overflow never draws ghost rhythm landmarks");
        LibertyInlineVelocity::DialogContent beatPreview(60,90,
            LibertyInlineVelocity::Curve::linear,
            [&](int,int,LibertyInlineVelocity::Curve,
                LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            },
            {{0,50},{960,65},{1920,70},{3840,80}},4,4,960,0);
        beatPreview.bindInputs();
        require(beatPreview.getRhythmicGuide().empty(),
            "disabled accents do not clutter velocity preview");
        beatPreview.setIntensity(0);
        beatPreview.setAccents(20);
        const auto previewGuide=beatPreview.getRhythmicGuide();
        require(previewGuide.size()==3
            &&previewGuide[0].localTick==0
            &&previewGuide[1].localTick==1920
            &&previewGuide[2].localTick==3840
            &&!dialogApplied,
            "rhythmic targets appear in preview without changing notes");
        beatPreview.setAccentPattern(AP::phrase2);
        require(beatPreview.getAccentPattern()==AP::phrase2
            &&beatPreview.getRhythmicGuide().size()==1
            &&beatPreview.getRhythmicGuide()[0].localTick==0
            &&!beatPreview.isSwingEnabled()
            &&!dialogApplied,
            "phrase profile is selectable and previews only the phrase start");
        beatPreview.setAccentPattern(AP::phrase8);
        require(beatPreview.getAccentPattern()==AP::phrase8
            &&beatPreview.getRhythmicGuide().size()==1
            &&!dialogApplied,
            "eight-bar profile selection does not edit MIDI");
        beatPreview.setAccentPattern(AP::pickup2);
        require(beatPreview.getAccentPattern()==AP::pickup2
            &&beatPreview.getRhythmicGuide().empty()
            &&!beatPreview.isSwingEnabled()
            &&!dialogApplied,
            "relance option selectable even before next phrase target");
        beatPreview.setAccentPattern(AP::pickup8);
        require(beatPreview.getAccentPattern()==AP::pickup8
            &&!dialogApplied,
            "eight-bar relance never edits notes during preview");
        beatPreview.setAccentPattern(AP::earlyPickup2);
        require(beatPreview.getAccentPattern()==AP::earlyPickup2
            &&beatPreview.getRhythmicGuide().empty()
            &&!beatPreview.isSwingEnabled()&&!dialogApplied,
            "early pickup can be selected without touching MIDI");
        beatPreview.setAccentPattern(AP::earlyPickup8);
        require(beatPreview.getAccentPattern()==AP::earlyPickup8
            &&!dialogApplied,
            "eight-bar early pickup stays non-destructive in preview");
        beatPreview.setAccentPattern(AP::fullPhrase2);
        require(beatPreview.getAccentPattern()==AP::fullPhrase2
            &&beatPreview.getRhythmicGuide().size()==1
            &&beatPreview.getRhythmicGuide()[0].localTick==0
            &&beatPreview.getRhythmicGuide()[0].primary
            &&!beatPreview.isSwingEnabled()&&!dialogApplied,
            "complete phrase is available in existing navy-blue window");
        beatPreview.setAccentPattern(AP::fullPhrase8);
        require(beatPreview.getAccentPattern()==AP::fullPhrase8
            &&!dialogApplied,
            "eight-bar complete phrase remains non-destructive");
        beatPreview.setAccentPattern(AP::buildup2);
        // This preview ends at tick 3840: the first pulse of the final
        // bar of a two-bar phrase lies exactly on the visible boundary.
        // The marker must be present, but the MIDI remains untouched.
        const auto shortRiseGuide=beatPreview.getRhythmicGuide();
        require(beatPreview.getAccentPattern()==AP::buildup2
            &&shortRiseGuide.size()==1
            &&shortRiseGuide[0].localTick==3840
            &&!shortRiseGuide[0].primary
            &&beatPreview.getCurrentPreviewVelocity(3)==84
            &&!beatPreview.isSwingEnabled()
            &&!dialogApplied,
            "short phrase shows its boundary buildup beat without editing MIDI");
        beatPreview.setAccentPattern(AP::buildup8);
        require(beatPreview.getAccentPattern()==AP::buildup8
            &&!dialogApplied,
            "eight-measure buildup remains preview-only until Apply");
        beatPreview.setAccentPattern(AP::longBuildup2);
        require(beatPreview.getAccentPattern()==AP::longBuildup2
            &&beatPreview.getRhythmicGuide().size()==5
            &&beatPreview.getRhythmicGuide()[0].localTick==0
            &&!beatPreview.isSwingEnabled()&&!dialogApplied,
            "long crescendo previews four beats in short selected phrase");
        beatPreview.setAccentPattern(AP::longBuildup8);
        require(beatPreview.getAccentPattern()==AP::longBuildup8
            &&!dialogApplied,
            "long eight-bar crescendo preview cannot mutate MIDI");
        beatPreview.setAccentPattern(AP::longFade2);
        const auto shortFadeGuide=beatPreview.getRhythmicGuide();
        require(beatPreview.getAccentPattern()==AP::longFade2
            &&shortFadeGuide.size()==5
            &&shortFadeGuide[0].localTick==0
            &&shortFadeGuide[0].primary
            &&!beatPreview.isSwingEnabled()
            &&!dialogApplied,
            "descending profile previews strong opening without editing MIDI");
        beatPreview.setAccentPattern(AP::longFade8);
        require(beatPreview.getAccentPattern()==AP::longFade8
            &&!dialogApplied,
            "eight-bar decrescendo can be previewed without applying MIDI");
        beatPreview.setAccentPattern(AP::arc2);
        const auto shortArcGuide=beatPreview.getRhythmicGuide();
        require(beatPreview.getAccentPattern()==AP::arc2
            &&shortArcGuide.size()==5
            &&shortArcGuide[4].localTick==3840
            &&shortArcGuide[4].primary
            &&!beatPreview.isSwingEnabled()&&!dialogApplied,
            "arc profile previews its peak without applying MIDI");
        beatPreview.setAccentPattern(AP::arc8);
        require(beatPreview.getAccentPattern()==AP::arc8
            &&!dialogApplied,
            "eight-bar dynamic arc remains preview-only until Apply");
        beatPreview.setAccentPattern(AP::strongBeats);
        require(beatPreview.getCurrentPreviewVelocity(0)==70
            &&beatPreview.getCurrentPreviewVelocity(1)==65
            &&beatPreview.getCurrentPreviewVelocity(2)==80
            &&beatPreview.getCurrentPreviewVelocity(3)==100
            &&!dialogApplied,
            "strong-beat preview exactly reflects accent computation");
        beatPreview.setAccentPattern(AP::backbeat);
        require(beatPreview.getAccentPattern()==AP::backbeat
            &&beatPreview.getCurrentPreviewVelocity(0)==50
            &&beatPreview.getCurrentPreviewVelocity(1)==85
            &&beatPreview.getCurrentPreviewVelocity(2)==70
            &&!dialogApplied,
            "backbeat preview reflects chosen style without applying");
        beatPreview.restoreInitialSettings();
        require(beatPreview.getAccentPattern()==AP::strongBeats
            &&beatPreview.getAccents()==0,
            "reset restores strong-beat profile");
        beatPreview.setIntensity(0);
        beatPreview.setGhostNotes(12);
        require(beatPreview.getGhostNotes()==12
            &&beatPreview.getCurrentPreviewVelocity(0)==50
            &&beatPreview.getCurrentPreviewVelocity(1)==53
            &&beatPreview.getCurrentPreviewVelocity(2)==70
            &&!dialogApplied,
            "ghost preview updates weaker beats without applying MIDI");
        beatPreview.restoreInitialSettings();
        require(beatPreview.getGhostNotes()==0,
            "reset clears ghost strength");
        LibertyInlineVelocity::DialogContent freeTimingPreview(60,100,
            LibertyInlineVelocity::Curve::linear,
            [&](int,int,LibertyInlineVelocity::Curve,
                LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,
                LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            },{{50,70},{1500,80}},4,4,960,0);
        freeTimingPreview.bindInputs();
        freeTimingPreview.setIntensity(0);
        freeTimingPreview.setAccents(20);
        freeTimingPreview.setGhostNotes(8);
        require(freeTimingPreview.getCurrentPreviewVelocity(0)==62,
            "without tolerance early downbeats remain ghosted");
        freeTimingPreview.setTolerance(10);
        require(freeTimingPreview.getTolerance()==10
            &&freeTimingPreview.getCurrentPreviewVelocity(0)==90
            &&freeTimingPreview.getCurrentPreviewVelocity(1)==72
            &&!dialogApplied,
            "tolerance preview recognizes early downbeats without MIDI commit");
        freeTimingPreview.restoreInitialSettings();
        require(freeTimingPreview.getTolerance()==0
            &&freeTimingPreview.getGhostNotes()==0,
            "reset restores strict musical grid");
        LibertyInlineVelocity::DialogContent swingPreview(60,100,
            LibertyInlineVelocity::Curve::linear,
            [&](int,int,LibertyInlineVelocity::Curve,
                LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,
                LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            },{{480,60},{720,70}},4,4,960,0);
        swingPreview.bindInputs();
        swingPreview.setIntensity(0);
        swingPreview.setAccents(14);
        swingPreview.setGhostNotes(8);
        require(!swingPreview.isSwingEnabled(),"swing disabled for strong beats");
        swingPreview.setAccentPattern(AP::offbeat);
        require(swingPreview.isSwingEnabled()
            &&swingPreview.getCurrentPreviewVelocity(0)==74
            &&swingPreview.getCurrentPreviewVelocity(1)==62,
            "straight offbeats drive default preview");
        swingPreview.setSwing(75);
        require(swingPreview.getSwing()==75
            &&swingPreview.getCurrentPreviewVelocity(0)==52
            &&swingPreview.getCurrentPreviewVelocity(1)==84
            &&!dialogApplied,
            "swung accents update preview but do not edit MIDI");
        swingPreview.restoreInitialSettings();
        require(swingPreview.getSwing()==50
            &&swingPreview.getAccentPattern()==AP::strongBeats
            &&!swingPreview.isSwingEnabled(),
            "reset restores straight rhythm and disables inactive swing");
        LibertyInlineVelocity::DialogContent softPreview(40,110,
            LibertyInlineVelocity::Curve::linear,
            [&](int,int,LibertyInlineVelocity::Curve,
                LibertyInlineVelocity::Mode,int,int,std::uint32_t,int,
                LibertyInlineVelocity::AccentPattern,int,int,int,bool,LibertyInlineVelocity::Curve){
                dialogApplied=true;
            },{{0,70},{120,70},{240,70}},4,4,960,0);
        softPreview.bindInputs();
        softPreview.setIntensity(0);
        softPreview.setAccentPattern(AP::everyBeat);
        softPreview.setAccents(20);
        softPreview.setGhostNotes(10);
        require(!softPreview.areProgressiveAccentsAvailable(),
            "progressive mode remains disabled when no tolerance is set");
        softPreview.setTolerance(25);
        require(softPreview.areProgressiveAccentsAvailable()
            &&softPreview.getCurrentPreviewVelocity(1)==90,
            "default discrete accents preserved in the live preview");
        softPreview.setProgressiveAccents(true);
        require(softPreview.getProgressiveAccents()
            &&softPreview.getCurrentPreviewVelocity(0)==90
            &&softPreview.getCurrentPreviewVelocity(1)==75
            &&softPreview.getCurrentPreviewVelocity(2)==60
            &&!dialogApplied,
            "live preview shows graduated accents without editing MIDI");
        softPreview.restoreInitialSettings();
        require(!softPreview.getProgressiveAccents()
            &&!softPreview.areProgressiveAccentsAvailable()
            &&softPreview.getTolerance()==0
            &&!dialogApplied,
            "reset returns to the validated rhythm settings");
        // Reset intentionally restores ALL defaults. Reconstruct the same
        // 70-velocity fixture and rhythmic amounts before measuring curves.
        softPreview.setIntensity(0);
        softPreview.setAccentPattern(AP::everyBeat);
        softPreview.setAccents(20);
        softPreview.setGhostNotes(10);
        softPreview.setTolerance(25);
        softPreview.setProgressiveAccents(true);
        require(softPreview.isAccentFalloffEnabled()
            &&softPreview.getAccentFalloff()==FC::linear
            &&softPreview.getCurrentPreviewVelocity(1)==75,
            "validated linear falloff remains the initial setting");
        softPreview.setAccentFalloff(FC::exponential);
        require(softPreview.getCurrentPreviewVelocity(1)==67
            &&!dialogApplied,
            "exponential falloff updates preview without MIDI mutation");
        softPreview.setAccentFalloff(FC::sCurve);
        require(softPreview.getCurrentPreviewVelocity(1)==75
            &&!dialogApplied,
            "S falloff updates the non-destructive preview");
        softPreview.restoreInitialSettings();
        require(softPreview.getAccentFalloff()==FC::linear
            &&!softPreview.isAccentFalloffEnabled(),
            "reset restores linear curve and hides inactive accent control");




        // Restore the three-note fixture for subsequent same-chord checks.
        midiClips[(size_t)multiClip].notes=baseline;
        require(owner.midiEngine.replaceNotes(midiClips[(size_t)multiClip].notes),
            "restore chord fixture after custom curve");
        midiClips[(size_t)multiClip].notes=owner.midiEngine.getNotesCopy();
        syncPlayback();clearArrangementHistory();
        // Relative mode applied to actual notes, preserving the difference
        // between simultaneous notes and leaving unselected MIDI untouched.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto beforeRelative=midiClips[(size_t)multiClip].notes;
        const int oldChordDifference=(int)beforeRelative[0].velocity
                                    -(int)beforeRelative[1].velocity;
        require(inlineMidiRampVelocitySelected(80,105,
            LibertyInlineVelocity::Curve::sCurve,
            LibertyInlineVelocity::Mode::relative),
            "relative MIDI velocity command applied");
        const auto afterRelative=midiClips[(size_t)multiClip].notes;
        require((int)afterRelative[0].velocity-(int)afterRelative[1].velocity
                    ==oldChordDifference,
            "relative MIDI mode preserves chord velocity differences");
        for(size_t i=0;i<beforeRelative.size();++i){
            const auto& a=beforeRelative[i];
            const auto& b=afterRelative[i];
            require(a.startTick==b.startTick && a.lengthTicks==b.lengthTicks
                &&a.pitch==b.pitch && a.channel==b.channel
                &&a.muted==b.muted && a.probability==b.probability,
                "relative curve preserves all other MIDI properties");
        }
        undoArrangement(false);
        for(size_t i=0;i<beforeRelative.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==beforeRelative[i].velocity,"relative MIDI curve Undo");
        undoArrangement(true);
        for(size_t i=0;i<afterRelative.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==afterRelative[i].velocity,"relative MIDI curve Redo");
        // Apply partial intensity to the actual clip. The preview and edit
        // share a pure transformation, with independent Undo and Redo.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto intensityBefore=midiClips[(size_t)multiClip].notes;
        const auto intensityExpected=LibertyInlineVelocity::transformVelocities(
            {{intensityBefore[0].startTick,(int)intensityBefore[0].velocity},
             {intensityBefore[1].startTick,(int)intensityBefore[1].velocity},
             {intensityBefore[2].startTick,(int)intensityBefore[2].velocity}},
            40,120,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,50);
        require(inlineMidiRampVelocitySelected(40,120,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::absolute,50),
            "partial MIDI velocity intensity edit");
        for(size_t i=0;i<intensityExpected.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==intensityExpected[i],
                "partial velocity MIDI result matches live preview");
        undoArrangement(false);
        for(size_t i=0;i<intensityBefore.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==intensityBefore[i].velocity,"partial MIDI intensity Undo");
        undoArrangement(true);
        for(size_t i=0;i<intensityExpected.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==intensityExpected[i],"partial MIDI intensity Redo");
        // Test actual MIDI clip humanisation, matching the preview, and
        // verify undo/redo retains all non-velocity MIDI attributes.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto humanBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> sourceHuman={
            {humanBefore[0].startTick,(int)humanBefore[0].velocity},
            {humanBefore[1].startTick,(int)humanBefore[1].velocity},
            {humanBefore[2].startTick,(int)humanBefore[2].velocity}};
        const auto baseHuman=LibertyInlineVelocity::transformVelocities(
            sourceHuman,50,105,LibertyInlineVelocity::Curve::sCurve,
            LibertyInlineVelocity::Mode::relative,60);
        const auto expectedHuman=LibertyInlineVelocity::humanizeVelocities(
            sourceHuman,baseHuman,13,0x2345abcdU);
        require(inlineMidiRampVelocitySelected(50,105,
            LibertyInlineVelocity::Curve::sCurve,
            LibertyInlineVelocity::Mode::relative,60,13,0x2345abcdU),
            "humanized MIDI velocities apply to selected clip");
        const auto humanAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<sourceHuman.size();++i){
            require(humanAfter[i].velocity==expectedHuman[i]
                &&humanAfter[i].startTick==humanBefore[i].startTick
                &&humanAfter[i].lengthTicks==humanBefore[i].lengthTicks
                &&humanAfter[i].pitch==humanBefore[i].pitch
                &&humanAfter[i].channel==humanBefore[i].channel
                &&humanAfter[i].muted==humanBefore[i].muted,
                "humanized clip matches preview and retains MIDI structure");
        }
        undoArrangement(false);
        for(size_t i=0;i<humanBefore.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==humanBefore[i].velocity,"humanized MIDI notes Undo");
        undoArrangement(true);
        for(size_t i=0;i<humanAfter.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==humanAfter[i].velocity,"humanized MIDI notes Redo");
        // Apply rhythmic accents with exactly the same musical meter,
        // velocity transform and clip offset as the dialog preview.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto beatBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> beatNotes={
            {beatBefore[0].startTick,(int)beatBefore[0].velocity},
            {beatBefore[1].startTick,(int)beatBefore[1].velocity},
            {beatBefore[2].startTick,(int)beatBefore[2].velocity}};
        const auto beatCurve=LibertyInlineVelocity::transformVelocities(
            beatNotes,45,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,50);
        const auto beatHumanized=LibertyInlineVelocity::humanizeVelocities(
            beatNotes,beatCurve,0,0x61b3e729U);
        const auto beatExpected=LibertyInlineVelocity::accentVelocities(
            beatNotes,beatHumanized,18,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm));
        require(inlineMidiRampVelocitySelected(45,110,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,50,0,0x61b3e729U,18),
            "rhythm accent edit applies within Arrangement");
        const auto beatAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<beatNotes.size();++i){
            require(beatAfter[i].velocity==beatExpected[i]
                &&beatAfter[i].startTick==beatBefore[i].startTick
                &&beatAfter[i].lengthTicks==beatBefore[i].lengthTicks
                &&beatAfter[i].pitch==beatBefore[i].pitch
                &&beatAfter[i].channel==beatBefore[i].channel
                &&beatAfter[i].muted==beatBefore[i].muted,
                "accent result matches exact preview without structural changes");
        }
        undoArrangement(false);
        for(size_t i=0;i<beatBefore.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==beatBefore[i].velocity,"accent MIDI velocity Undo");
        undoArrangement(true);
        for(size_t i=0;i<beatAfter.size();++i)
            require(midiClips[(size_t)multiClip].notes[i].velocity
                ==beatAfter[i].velocity,"accent MIDI velocity Redo");
        // New accent profiles share Arrangement Undo/Redo and note safety.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto profileBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> profileNotes={
            {profileBefore[0].startTick,(int)profileBefore[0].velocity},
            {profileBefore[1].startTick,(int)profileBefore[1].velocity},
            {profileBefore[2].startTick,(int)profileBefore[2].velocity}};
        const auto profileCurve=LibertyInlineVelocity::transformVelocities(
            profileNotes,45,110,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,50);
        const auto profileExpected=LibertyInlineVelocity::accentVelocities(
            profileNotes,profileCurve,19,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::everyBeat);
        require(inlineMidiRampVelocitySelected(45,110,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,50,0,0x61b3e729U,19,
            AP::everyBeat),"new accent profile applies in Arrangement");
        const auto profileAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<profileNotes.size();++i)
            require((int)profileAfter[i].velocity==profileExpected[i]
                &&profileAfter[i].startTick==profileBefore[i].startTick
                &&profileAfter[i].lengthTicks==profileBefore[i].lengthTicks
                &&profileAfter[i].pitch==profileBefore[i].pitch,
                "new accents match preview and preserve MIDI properties");
        undoArrangement(false);
        for(size_t i=0;i<profileNotes.size();++i)
            require(profileBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "new accents Undo");
        undoArrangement(true);
        for(size_t i=0;i<profileNotes.size();++i)
            require(profileAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "new accents Redo");
        // Apply ghost-only adjustment with the real Arrangement transaction.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto ghostBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> ghostNotes={
            {ghostBefore[0].startTick,(int)ghostBefore[0].velocity},
            {ghostBefore[1].startTick,(int)ghostBefore[1].velocity},
            {ghostBefore[2].startTick,(int)ghostBefore[2].velocity}};
        const auto ghostBase=LibertyInlineVelocity::transformVelocities(
            ghostNotes,40,100,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0);
        const auto ghostExpected=LibertyInlineVelocity::accentVelocities(
            ghostNotes,ghostBase,0,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::backbeat,13);
        require(ghostExpected!=std::vector<int>(
                {ghostBefore[0].velocity,ghostBefore[1].velocity,
                 ghostBefore[2].velocity}),
            "ghost edit fixture has non-accented notes to change");
        require(inlineMidiRampVelocitySelected(40,100,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,0,
            AP::backbeat,13),"ghost dynamics apply within Arrangement");
        const auto ghostAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<ghostNotes.size();++i)
            require((int)ghostAfter[i].velocity==ghostExpected[i]
                &&ghostAfter[i].startTick==ghostBefore[i].startTick
                &&ghostAfter[i].lengthTicks==ghostBefore[i].lengthTicks
                &&ghostAfter[i].pitch==ghostBefore[i].pitch,
                "ghost result matches preview and preserves MIDI fields");
        undoArrangement(false);
        for(size_t i=0;i<ghostNotes.size();++i)
            require(ghostBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "ghost edit Undo");
        undoArrangement(true);
        for(size_t i=0;i<ghostNotes.size();++i)
            require(ghostAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "ghost edit Redo");
        // Preview and Arrangement share the tolerance-aware calculation.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto toleranceBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> toleranceNotes={
            {toleranceBefore[0].startTick,(int)toleranceBefore[0].velocity},
            {toleranceBefore[1].startTick,(int)toleranceBefore[1].velocity},
            {toleranceBefore[2].startTick,(int)toleranceBefore[2].velocity}};
        const auto toleranceCurve=LibertyInlineVelocity::transformVelocities(
            toleranceNotes,45,95,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0);
        const auto toleranceExpected=LibertyInlineVelocity::accentVelocities(
            toleranceNotes,toleranceCurve,12,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::strongBeats,8,15);
        require(inlineMidiRampVelocitySelected(45,95,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,12,
            AP::strongBeats,8,15),"tolerance accents apply to the Arrangement");
        const auto toleranceAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<toleranceNotes.size();++i)
            require((int)toleranceAfter[i].velocity==toleranceExpected[i]
                &&toleranceAfter[i].startTick==toleranceBefore[i].startTick
                &&toleranceAfter[i].lengthTicks==toleranceBefore[i].lengthTicks
                &&toleranceAfter[i].pitch==toleranceBefore[i].pitch
                &&toleranceAfter[i].channel==toleranceBefore[i].channel,
                "tolerance changes velocities only, exactly as in preview");
        undoArrangement(false);
        for(size_t i=0;i<toleranceNotes.size();++i)
            require(toleranceBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "tolerance edit Undo");
        undoArrangement(true);
        for(size_t i=0;i<toleranceNotes.size();++i)
            require(toleranceAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "tolerance edit Redo");
        // End-to-end swing preview/Apply parity with complete MIDI Undo/Redo.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto swingBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> swingNotes={
            {swingBefore[0].startTick,(int)swingBefore[0].velocity},
            {swingBefore[1].startTick,(int)swingBefore[1].velocity},
            {swingBefore[2].startTick,(int)swingBefore[2].velocity}};
        const auto swingBase=LibertyInlineVelocity::transformVelocities(
            swingNotes,40,100,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0);
        const auto swingExpected=LibertyInlineVelocity::accentVelocities(
            swingNotes,swingBase,12,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::offbeat,9,15,75);
        require(inlineMidiRampVelocitySelected(40,100,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,12,
            AP::offbeat,9,15,75),"swung MIDI accents apply in Arrangement");
        const auto swingAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<swingNotes.size();++i)
            require((int)swingAfter[i].velocity==swingExpected[i]
                &&swingAfter[i].startTick==swingBefore[i].startTick
                &&swingAfter[i].lengthTicks==swingBefore[i].lengthTicks
                &&swingAfter[i].pitch==swingBefore[i].pitch
                &&swingAfter[i].channel==swingBefore[i].channel,
                "swing edits velocity only and matches full preview");
        undoArrangement(false);
        for(size_t i=0;i<swingNotes.size();++i)
            require(swingBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "swing edit Undo");
        undoArrangement(true);
        for(size_t i=0;i<swingNotes.size();++i)
            require(swingAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "swing edit Redo");
        // Real MIDI edit with progressive accents and complete Undo/Redo.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto softBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> softNotes={
            {softBefore[0].startTick,(int)softBefore[0].velocity},
            {softBefore[1].startTick,(int)softBefore[1].velocity},
            {softBefore[2].startTick,(int)softBefore[2].velocity}};
        const auto softBase=LibertyInlineVelocity::transformVelocities(
            softNotes,40,100,LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0);
        const auto softExpected=LibertyInlineVelocity::accentVelocities(
            softNotes,softBase,17,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::everyBeat,9,25,50,true);
        require(inlineMidiRampVelocitySelected(40,100,
            LibertyInlineVelocity::Curve::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,17,
            AP::everyBeat,9,25,50,true),
            "progressive rhythmic accents apply inside Arrangement");
        const auto softAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<softNotes.size();++i)
            require((int)softAfter[i].velocity==softExpected[i]
                &&softAfter[i].startTick==softBefore[i].startTick
                &&softAfter[i].lengthTicks==softBefore[i].lengthTicks
                &&softAfter[i].pitch==softBefore[i].pitch
                &&softAfter[i].channel==softBefore[i].channel,
                "progressive edit matches preview and preserves MIDI fields");
        undoArrangement(false);
        for(size_t i=0;i<softNotes.size();++i)
            require(softBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "progressive groove Undo");
        undoArrangement(true);
        for(size_t i=0;i<softNotes.size();++i)
            require(softAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "progressive groove Redo");
        // Real Arrangement transaction, with a non-default S-shaped accent.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto shapedBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> shapedNotes={
            {shapedBefore[0].startTick,(int)shapedBefore[0].velocity},
            {shapedBefore[1].startTick,(int)shapedBefore[1].velocity},
            {shapedBefore[2].startTick,(int)shapedBefore[2].velocity}};
        const auto shapedBase=LibertyInlineVelocity::transformVelocities(
            shapedNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto shapedExpected=LibertyInlineVelocity::accentVelocities(
            shapedNotes,shapedBase,17,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::everyBeat,9,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,17,
            AP::everyBeat,9,25,50,true,FC::sCurve),
            "S-shaped MIDI accent edits apply in Arrangement");
        const auto shapedAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<shapedNotes.size();++i)
            require((int)shapedAfter[i].velocity==shapedExpected[i]
                &&shapedAfter[i].startTick==shapedBefore[i].startTick
                &&shapedAfter[i].lengthTicks==shapedBefore[i].lengthTicks
                &&shapedAfter[i].pitch==shapedBefore[i].pitch
                &&shapedAfter[i].channel==shapedBefore[i].channel,
                "S falloff preserves MIDI structure and preview parity");
        undoArrangement(false);
        for(size_t i=0;i<shapedNotes.size();++i)
            require(shapedBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "S-shaped accent Undo");
        undoArrangement(true);
        for(size_t i=0;i<shapedNotes.size();++i)
            require(shapedAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "S-shaped accent Redo");
        // Phrase mode follows the same Arrangement transaction and Undo path.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto phraseBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> phraseNotes={
            {phraseBefore[0].startTick,(int)phraseBefore[0].velocity},
            {phraseBefore[1].startTick,(int)phraseBefore[1].velocity},
            {phraseBefore[2].startTick,(int)phraseBefore[2].velocity}};
        const auto phraseBase=LibertyInlineVelocity::transformVelocities(
            phraseNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto phraseExpected=LibertyInlineVelocity::accentVelocities(
            phraseNotes,phraseBase,16,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::phrase4,9,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,16,
            AP::phrase4,9,25,50,true,FC::sCurve),
            "phrase-level MIDI accents apply directly in Arrangement");
        const auto phraseAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<phraseNotes.size();++i)
            require((int)phraseAfter[i].velocity==phraseExpected[i]
                &&phraseAfter[i].startTick==phraseBefore[i].startTick
                &&phraseAfter[i].lengthTicks==phraseBefore[i].lengthTicks
                &&phraseAfter[i].pitch==phraseBefore[i].pitch
                &&phraseAfter[i].channel==phraseBefore[i].channel,
                "phrase edit preserves all non-velocity note fields");
        undoArrangement(false);
        for(size_t i=0;i<phraseNotes.size();++i)
            require(phraseBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "phrase accent Undo");
        undoArrangement(true);
        for(size_t i=0;i<phraseNotes.size();++i)
            require(phraseAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "phrase accent Redo");
        // Pickup profiles use the same undoable Arrangement MIDI operation.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto pickupBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> pickupNotes={
            {pickupBefore[0].startTick,(int)pickupBefore[0].velocity},
            {pickupBefore[1].startTick,(int)pickupBefore[1].velocity},
            {pickupBefore[2].startTick,(int)pickupBefore[2].velocity}};
        const auto pickupBase=LibertyInlineVelocity::transformVelocities(
            pickupNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto pickupExpected=LibertyInlineVelocity::accentVelocities(
            pickupNotes,pickupBase,16,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::pickup4,9,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,16,
            AP::pickup4,9,25,50,true,FC::sCurve),
            "relance accents apply directly to Arrangement notes");
        const auto pickupAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<pickupNotes.size();++i)
            require((int)pickupAfter[i].velocity==pickupExpected[i]
                &&pickupAfter[i].startTick==pickupBefore[i].startTick
                &&pickupAfter[i].lengthTicks==pickupBefore[i].lengthTicks
                &&pickupAfter[i].pitch==pickupBefore[i].pitch
                &&pickupAfter[i].channel==pickupBefore[i].channel,
                "relance note edit matches preview without moving notes");
        undoArrangement(false);
        for(size_t i=0;i<pickupNotes.size();++i)
            require(pickupBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "relance accent Undo restores original MIDI");
        undoArrangement(true);
        for(size_t i=0;i<pickupNotes.size();++i)
            require(pickupAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "relance accent Redo restores edited MIDI");
        // Real anticipated relance edit, including structure and undo/redo.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto earlyBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> earlyNotes={
            {earlyBefore[0].startTick,(int)earlyBefore[0].velocity},
            {earlyBefore[1].startTick,(int)earlyBefore[1].velocity},
            {earlyBefore[2].startTick,(int)earlyBefore[2].velocity}};
        const auto earlyBase=LibertyInlineVelocity::transformVelocities(
            earlyNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto earlyExpected=LibertyInlineVelocity::accentVelocities(
            earlyNotes,earlyBase,16,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::earlyPickup4,9,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,16,
            AP::earlyPickup4,9,25,50,true,FC::sCurve),
            "anticipated relance applies inside Arrangement");
        const auto earlyAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<earlyNotes.size();++i)
            require((int)earlyAfter[i].velocity==earlyExpected[i]
                &&earlyAfter[i].startTick==earlyBefore[i].startTick
                &&earlyAfter[i].lengthTicks==earlyBefore[i].lengthTicks
                &&earlyAfter[i].pitch==earlyBefore[i].pitch
                &&earlyAfter[i].channel==earlyBefore[i].channel,
                "anticipated relance edits velocities only");
        undoArrangement(false);
        for(size_t i=0;i<earlyNotes.size();++i)
            require(earlyBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "anticipated relance Undo");
        undoArrangement(true);
        for(size_t i=0;i<earlyNotes.size();++i)
            require(earlyAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "anticipated relance Redo");
        // Real complete-phrase MIDI edit uses existing Undo/Redo history.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto fullBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> fullNotes={
            {fullBefore[0].startTick,(int)fullBefore[0].velocity},
            {fullBefore[1].startTick,(int)fullBefore[1].velocity},
            {fullBefore[2].startTick,(int)fullBefore[2].velocity}};
        const auto fullBase=LibertyInlineVelocity::transformVelocities(
            fullNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto fullExpected=LibertyInlineVelocity::accentVelocities(
            fullNotes,fullBase,20,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::fullPhrase4,8,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,20,
            AP::fullPhrase4,8,25,50,true,FC::sCurve),
            "combined complete phrase applies in Arrangement");
        const auto fullAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<fullNotes.size();++i)
            require((int)fullAfter[i].velocity==fullExpected[i]
                &&fullAfter[i].startTick==fullBefore[i].startTick
                &&fullAfter[i].lengthTicks==fullBefore[i].lengthTicks
                &&fullAfter[i].pitch==fullBefore[i].pitch
                &&fullAfter[i].channel==fullBefore[i].channel,
                "combined phrase only updates velocity fields");
        undoArrangement(false);
        for(size_t i=0;i<fullNotes.size();++i)
            require(fullBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "combined phrase Undo");
        undoArrangement(true);
        for(size_t i=0;i<fullNotes.size();++i)
            require(fullAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "combined phrase Redo");
        // Buildup is a normal undoable Arrangement velocity edit.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto riseBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> riseNotes={
            {riseBefore[0].startTick,(int)riseBefore[0].velocity},
            {riseBefore[1].startTick,(int)riseBefore[1].velocity},
            {riseBefore[2].startTick,(int)riseBefore[2].velocity}};
        const auto riseBase=LibertyInlineVelocity::transformVelocities(
            riseNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto riseExpected=LibertyInlineVelocity::accentVelocities(
            riseNotes,riseBase,20,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::buildup4,8,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,20,
            AP::buildup4,8,25,50,true,FC::sCurve),
            "rising MIDI fill applies in Arrangement");
        const auto riseAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<riseNotes.size();++i)
            require((int)riseAfter[i].velocity==riseExpected[i]
                &&riseAfter[i].startTick==riseBefore[i].startTick
                &&riseAfter[i].lengthTicks==riseBefore[i].lengthTicks
                &&riseAfter[i].pitch==riseBefore[i].pitch
                &&riseAfter[i].channel==riseBefore[i].channel,
                "buildup preserves timing, duration, pitch and channel");
        undoArrangement(false);
        for(size_t i=0;i<riseNotes.size();++i)
            require(riseBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "rising fill Undo");
        undoArrangement(true);
        for(size_t i=0;i<riseNotes.size();++i)
            require(riseAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "rising fill Redo");
        // Full-cycle MIDI crescendo participates in the same Arrangement
        // edit history, preserving pitch/timing/duration on every note.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto longBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> longNotes={
            {longBefore[0].startTick,(int)longBefore[0].velocity},
            {longBefore[1].startTick,(int)longBefore[1].velocity},
            {longBefore[2].startTick,(int)longBefore[2].velocity}};
        const auto longBase=LibertyInlineVelocity::transformVelocities(
            longNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto longExpected=LibertyInlineVelocity::accentVelocities(
            longNotes,longBase,20,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::longBuildup4,8,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,20,
            AP::longBuildup4,8,25,50,true,FC::sCurve),
            "long crescendo applies within MIDI Arrangement");
        const auto longAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<longNotes.size();++i)
            require((int)longAfter[i].velocity==longExpected[i]
                &&longAfter[i].startTick==longBefore[i].startTick
                &&longAfter[i].lengthTicks==longBefore[i].lengthTicks
                &&longAfter[i].pitch==longBefore[i].pitch
                &&longAfter[i].channel==longBefore[i].channel,
                "long crescendo edits only velocity, preserving all MIDI structure");
        undoArrangement(false);
        for(size_t i=0;i<longNotes.size();++i)
            require(longBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "long crescendo Undo returns to original dynamics");
        undoArrangement(true);
        for(size_t i=0;i<longNotes.size();++i)
            require(longAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "long crescendo Redo reapplies chosen dynamics");
        // Real long decrescendo in Arrangement must remain a velocity-only
        // undoable edit, preserving pitch, channel and note timing.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto fadeBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> fadeNotes={
            {fadeBefore[0].startTick,(int)fadeBefore[0].velocity},
            {fadeBefore[1].startTick,(int)fadeBefore[1].velocity},
            {fadeBefore[2].startTick,(int)fadeBefore[2].velocity}};
        const auto fadeBase=LibertyInlineVelocity::transformVelocities(
            fadeNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto fadeExpected=LibertyInlineVelocity::accentVelocities(
            fadeNotes,fadeBase,20,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::longFade4,8,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,20,
            AP::longFade4,8,25,50,true,FC::sCurve),
            "long decrescendo applies to selected Arrangement notes");
        const auto fadeAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<fadeNotes.size();++i)
            require((int)fadeAfter[i].velocity==fadeExpected[i]
                &&fadeAfter[i].startTick==fadeBefore[i].startTick
                &&fadeAfter[i].lengthTicks==fadeBefore[i].lengthTicks
                &&fadeAfter[i].pitch==fadeBefore[i].pitch
                &&fadeAfter[i].channel==fadeBefore[i].channel,
                "descending MIDI envelope preserves structure and timing");
        undoArrangement(false);
        for(size_t i=0;i<fadeNotes.size();++i)
            require(fadeBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "long decrescendo Undo");
        undoArrangement(true);
        for(size_t i=0;i<fadeNotes.size();++i)
            require(fadeAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "long decrescendo Redo");
        // An arc is an ordinary, undoable Arrangement velocity-only edit.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;inlineMidiSelectedNotes={0,1,2};
        const auto arcBefore=midiClips[(size_t)multiClip].notes;
        const std::vector<LibertyInlineVelocity::PreviewNote> arcNotes={
            {arcBefore[0].startTick,(int)arcBefore[0].velocity},
            {arcBefore[1].startTick,(int)arcBefore[1].velocity},
            {arcBefore[2].startTick,(int)arcBefore[2].velocity}};
        const auto arcBase=LibertyInlineVelocity::transformVelocities(
            arcNotes,40,100,FC::linear,LibertyInlineVelocity::Mode::relative,0);
        const auto arcExpected=LibertyInlineVelocity::accentVelocities(
            arcNotes,arcBase,20,owner.timeSignatureNumerator,
            owner.timeSignatureDenominator,MidiEngine::ticksPerQuarterNote,
            MidiEngine::secondsToTick(
                midiClips[(size_t)multiClip].startSeconds,owner.tempoBpm),
            AP::arc4,8,25,50,true,FC::sCurve);
        require(inlineMidiRampVelocitySelected(40,100,FC::linear,
            LibertyInlineVelocity::Mode::relative,0,0,0x61b3e729U,20,
            AP::arc4,8,25,50,true,FC::sCurve),
            "MIDI arc applies correctly to selected Arrangement notes");
        const auto arcAfter=midiClips[(size_t)multiClip].notes;
        for(size_t i=0;i<arcNotes.size();++i)
            require((int)arcAfter[i].velocity==arcExpected[i]
                &&arcAfter[i].startTick==arcBefore[i].startTick
                &&arcAfter[i].lengthTicks==arcBefore[i].lengthTicks
                &&arcAfter[i].pitch==arcBefore[i].pitch
                &&arcAfter[i].channel==arcBefore[i].channel,
                "arc changes velocity only without disturbing note structure");
        undoArrangement(false);
        for(size_t i=0;i<arcNotes.size();++i)
            require(arcBefore[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "dynamic arc Undo restores original velocities");
        undoArrangement(true);
        for(size_t i=0;i<arcNotes.size();++i)
            require(arcAfter[i].velocity==
                midiClips[(size_t)multiClip].notes[i].velocity,
                "dynamic arc Redo restores the applied envelope");
        // Full mouse-tool coverage for EDITION DIRECTE in Arrangement.
        // These are real controller operations, not dummy button callbacks:
        // seven tools act on MIDI notes; outside this mode clips keep control.
        const auto noteToolOriginal=midiClips[(size_t)multiClip].notes;
        auto toolFirst=noteToolOriginal[0];
        toolFirst.startTick=240;toolFirst.lengthTicks=720;
        toolFirst.pitch=60;toolFirst.channel=1;toolFirst.muted=false;
        auto toolSecond=toolFirst;toolSecond.startTick=960;
        auto toolThird=toolFirst;
        toolThird.startTick=1920;toolThird.pitch=67;
        const std::vector<MidiEngine::NoteEvent> noteToolFixture={
            toolFirst,toolSecond,toolThird};
        auto resetMidiToolFixture=[&](){
            if(!isActiveClip(false,multiClip))selectClip(false,multiClip);
            midiClips[(size_t)multiClip].notes=noteToolFixture;
            require(owner.midiEngine.replaceNotes(noteToolFixture),
                "MIDI tool fixture loads its own three notes");
            inlineMidiFinishGesture();
            inlineMidiClearSelection();
            inlineMidiMode=true;
            inlineMidiVelocityMode=false;
            syncPlayback();clearArrangementHistory();
        };
        resetMidiToolFixture();
        auto toolPoint=[&](int index){
            const auto& c=midiClips[(size_t)multiClip];
            return inlineMidiNoteBounds(c,false,c.notes[(size_t)index])
                .getIntersection(inlineMidiArea(c,false)).getCentre();
        };
        auto note0=toolPoint(0);
        require(!note0.isOrigin(),"MIDI tool testing note is visible");
        activeArrangeTool=1;
        require(inlineMidiToolDown(note0,false)&&inlineMidiMarquee,
            "Rectangle tool starts MIDI note selection");
        inlineMidiMarqueeDrag(toolPoint(1));
        inlineMidiCompleteGesture();
        require(inlineMidiSelectedNotes.size()>=2,
            "Rectangle tool selects notes instead of entire MIDI clips");
        resetMidiToolFixture();
        activeArrangeTool=2;
        const auto noteArea=inlineMidiArea(midiClips[(size_t)multiClip],false);
        const auto pencilPoint=juce::Point<int>(note0.x,noteArea.getY()+2);
        beginArrangementEdit();
        require(inlineMidiToolDown(pencilPoint,false),"Pencil MIDI click is handled");
        finishArrangementEdit();
        require(midiClips[(size_t)multiClip].notes.size()==4,
            "Pencil creates a real note in Arrangement");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==3,
            "Pencil MIDI Undo");
        resetMidiToolFixture();
        activeArrangeTool=3;
        beginArrangementEdit();
        require(inlineMidiToolDown(toolPoint(0),false),
            "Eraser MIDI click is handled");
        finishArrangementEdit();
        require(midiClips[(size_t)multiClip].notes.size()==2,
            "Eraser removes a note, not the whole clip");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==3,
            "Eraser MIDI Undo");
        resetMidiToolFixture();
        activeArrangeTool=4;
        beginArrangementEdit();
        require(inlineMidiToolDown(toolPoint(0),false),
            "Scissors MIDI click is handled");
        finishArrangementEdit();
        const auto splitNotes=midiClips[(size_t)multiClip].notes;
        require(splitNotes.size()==4
            &&splitNotes[0].lengthTicks+splitNotes[1].lengthTicks==720,
            "Scissors divides duration without destroying other notes");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==3,
            "Scissors MIDI Undo");
        resetMidiToolFixture();
        activeArrangeTool=5;
        beginArrangementEdit();
        require(inlineMidiToolDown(toolPoint(0),false),
            "Glue MIDI click is handled");
        finishArrangementEdit();
        const auto gluedNotes=midiClips[(size_t)multiClip].notes;
        require(gluedNotes.size()==2
            &&gluedNotes[0].startTick==240
            &&gluedNotes[0].lengthTicks==1440,
            "Glue joins adjacent notes of same pitch and channel");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes.size()==3,
            "Glue MIDI Undo");
        resetMidiToolFixture();
        activeArrangeTool=6;
        beginArrangementEdit();
        require(inlineMidiToolDown(toolPoint(0),false),
            "Mute MIDI click is handled");
        finishArrangementEdit();
        require(midiClips[(size_t)multiClip].notes[0].muted
            &&!midiClips[(size_t)multiClip].notes[1].muted,
            "Mute only silences target MIDI note");
        undoArrangement(false);
        require(!midiClips[(size_t)multiClip].notes[0].muted,
            "Mute MIDI Undo restores original note");
        resetMidiToolFixture();
        activeArrangeTool=7;
        const auto stretchPoint=toolPoint(0);
        beginArrangementEdit();
        require(inlineMidiToolDown(stretchPoint,false)
            &&inlineMidiDragging&&inlineMidiResizing,
            "Stretch MIDI tool begins a real note-length gesture");
        const auto stretchDelta=juce::jmax(
            40,(int)std::ceil(2.0*MidiEngine::tickToSeconds(
                MidiEngine::ticksPerQuarterNote,owner.tempoBpm)
                *getLibertyTimelinePixelsPerSecond()));
        inlineMidiDrag(stretchPoint.translated(stretchDelta,0));
        inlineMidiCompleteGesture();
        finishArrangementEdit();
        require(midiClips[(size_t)multiClip].notes[0].lengthTicks>720,
            "Stretch changes the target note duration");
        undoArrangement(false);
        require(midiClips[(size_t)multiClip].notes[0].lengthTicks==720,
            "Stretch MIDI Undo restores original length");
        resetMidiToolFixture();
        activeArrangeTool=3;inlineMidiMode=false;
        require(!inlineMidiToolDown(toolPoint(0),false),
            "MIDI note tools never intercept ordinary clip Arrangement mode");
        midiClips[(size_t)multiClip].notes=noteToolOriginal;
        require(owner.midiEngine.replaceNotes(noteToolOriginal),
            "restore original Arrangement test notes");
        syncPlayback();clearArrangementHistory();
        activeArrangeTool=0;inlineMidiMode=true;inlineMidiClearSelection();
        // A selection confined to one chord cannot define a time ramp.
        inlineMidiSelectedClipId=midiClips[(size_t)multiClip].id;
        inlineMidiSelectedInstrument=false;
        inlineMidiSelectedNotes={0,1};
        const auto sameTickBefore=midiClips[(size_t)multiClip].notes;
        require(!inlineMidiRampVelocitySelected(40,120),
            "same-time chord rejects undefined velocity ramp");
        const auto sameTickAfter=midiClips[(size_t)multiClip].notes;
        require(sameTickBefore[0].velocity==sameTickAfter[0].velocity
            && sameTickBefore[1].velocity==sameTickAfter[1].velocity,
            "rejected chord ramp does not change MIDI notes");
        inlineMidiVelocityMode=false;inlineMidiMode=false;inlineMidiClearSelection();
        // Capture the real JUCE painting for visual inspection, without opening a window.
        owner.setSize(1600,1500);setBounds(owner.getLocalBounds());toFront(false);
        auto preview=owner.createComponentSnapshot({owner.trackHeaderWidth,owner.getArrangeTop(),900,juce::jmin(1000,owner.getMixerTop()-owner.getArrangeTop())});
        auto output=juce::File("/private/tmp/Liberty-build-arm64/clip-names-preview.png").createOutputStream();
        if(output){juce::PNGImageFormat format;format.writeImageToStream(preview,*output);}
        // Test the actual silence transaction, source preservation, Undo/Redo
        // and native project writer/reader with an independent fixture.
        {
            clearArrangementHistory();inlineMidiMode=false;
            auto pcm=std::make_shared<juce::AudioBuffer<float>>(2,48000);pcm->clear();
            for(int i=0;i<48000;++i)if(i<12000||i>=36000)
                for(int ch=0;ch<2;++ch)pcm->setSample(ch,i,.15f*std::sin(i*.09f));
            AudioClip fixture;fixture.id="silence-final-fixture";fixture.sourceName="Silence test";
            fixture.sourceBuffer=pcm;fixture.sourceSampleRate=48000.;fixture.lengthSeconds=1.;
            fixture.fadeInSeconds=.02;fixture.fadeOutSeconds=.03;fixture.fadeInCurve=5;fixture.fadeOutCurve=3;
            require(owner.audioEngine.replaceArrangementAudioClips(0,{fixture}),"silence final seed");
            refreshAudio(0);selectedAudio={{0,fixture.id}};
            SilenceJob job;job.key={0,fixture.id};job.clip=fixture;job.count=48000;job.cuts={{14400,33600}};
            const auto selection=selectedAudio;
            const auto signature=captureArrangement().signature;
            SilencePreviewPanel panel({job},[](const std::vector<SilenceJob>&){return false;},[]()->AudioEngine*{return nullptr;},5.);
            require(panel.controlsWithinBoundsForTest(),"silence final layout non-overlap");
            require(!applySilencePlan({job},"stale",selection,5.),"silence stale plan rejected");
            require(applySilencePlan({job},signature,selection,5.),"silence final apply");
            auto verify=[&](bool shared){
                const auto clips=owner.audioEngine.getArrangementAudioClips(0);
                require(clips.size()==2,"silence final two regions");
                require(std::abs(clips[0].lengthSeconds-.3)<1.e-8&&std::abs(clips[1].startSeconds-.7)<1.e-8,
                    "silence final fixed timeline");
                require(clips[0].fadeInSeconds==.02&&clips[0].fadeInCurve==5&&clips[1].fadeOutSeconds==.03&&clips[1].fadeOutCurve==3,
                    "silence final preserves edge fades");
                require(std::abs(clips[0].fadeOutSeconds-.005)<1.e-9&&std::abs(clips[1].fadeInSeconds-.005)<1.e-9,
                    "silence final automatic fades");
                require(clips[0].sourceBuffer&&clips[1].sourceBuffer,"silence final source buffers");
                if(shared)require(clips[0].sourceBuffer==pcm&&clips[1].sourceBuffer==pcm,"silence final zero source copies");
                require(std::abs(clips[1].trimStartFraction-.7)<1.e-8,"silence final source position");
            };
            verify(true);
            require(undoArrangement(false)&&owner.audioEngine.getArrangementAudioClips(0).size()==1,"silence final undo");
            require(undoArrangement(true),"silence final redo");verify(true);
            const auto file=directory.getChildFile("Silence-final.liberty");
            require(owner.saveProjectToFile(file)&&owner.loadProjectFromFile(file),"silence final project roundtrip");
            verify(false);
        }
        // Native hierarchy fixture: use four real audio regions and preserve
        // their shared media through hierarchical duplication and project IO.
        {
            clearArrangementHistory();selectedClipIds.clear();
            auto regions=owner.audioEngine.getArrangementAudioClips(0);
            require(regions.size()==2,"hierarchy native seed regions");
            for(int i=0;i<2;++i){auto copy=regions[(size_t)i];copy.id=juce::Uuid().toString();copy.startSeconds+=2.;regions.push_back(std::move(copy));}
            require(owner.audioEngine.replaceArrangementAudioClips(0,regions),"hierarchy native publication");
            refreshAudio(0);
            selectedAudio={{0,regions[0].id},{0,regions[1].id}};
            require(editPermanentGroup(54,"Parent natif",2),"hierarchy native parent");
            const auto parent=groupFor(audioGroupKey(regions[0].id));
            selectedAudio={{0,regions[2].id},{0,regions[3].id}};
            require(editPermanentGroup(54,"Enfant natif",19),"hierarchy native child");
            const auto child=groupFor(audioGroupKey(regions[2].id));
            require(changeGroupParent(child,parent),"hierarchy native attach");
            require(!changeGroupParent(parent,child),"hierarchy native cycle rejection");
            {
                const auto tree=visiblePermanentGroupTree({});
                require(tree.size()==2&&tree[0].id==parent&&tree[0].depth==0&&tree[0].hasChildren&&
                    tree[1].id==child&&tree[1].depth==1&&!tree[1].hasChildren,"performance tree preorder");
                const auto folded=visiblePermanentGroupTree({parent});
                require(folded.size()==1&&folded[0].id==parent,"performance tree collapsed");
                require(selectPermanentIds({child})&&selectedAudio.size()==2&&
                    selectedAudio.count({0,regions[2].id})&&selectedAudio.count({0,regions[3].id}),"performance subgroup selection");
                PermanentGroupManager manager(this);require(manager.layoutValid(),"performance tree layout");
            }
            require(undoArrangement(false)&&permanentGroups.at(child).parent.isEmpty(),"hierarchy undo parent");
            require(undoArrangement(true)&&permanentGroups.at(child).parent==parent,"hierarchy redo parent");
            selectedAudio={{0,regions[3].id}};selectedClipIds.clear();expandPermanentSelection();
            require(selectedAudio.size()==4,"hierarchy native root selection");
            require(editPermanentGroup(56,{},0,parent)&&lockedMember(audioGroupKey(regions[3].id)),"hierarchy native inherited lock");
            require(!applyGroupClipOperation(10),"hierarchy locked duplicate refusal");
            require(editPermanentGroup(56,{},0,parent),"hierarchy unlock");
            require(applyGroupClipOperation(10),"hierarchy native duplicate");
            require(permanentGroups.size()==4&&owner.audioEngine.getArrangementAudioClips(0).size()==8,"hierarchy copy counts");
            const auto roots=selectedPermanentGroups();require(roots.size()==1,"hierarchy copied root");
            const auto copied=*roots.begin();
            require(copied!=parent&&groupDescendants({copied}).size()==2&&hierarchicalMembers({copied}).size()==4,"hierarchy copied subtree");
            require(undoArrangement(false)&&permanentGroups.size()==2,"hierarchy undo copy");
            require(undoArrangement(true)&&permanentGroups.size()==4,"hierarchy redo copy");
            const auto file=directory.getChildFile("Hierarchy-final.liberty");
            require(owner.saveProjectToFile(file)&&owner.loadProjectFromFile(file),"hierarchy native project roundtrip");
            require(permanentGroups.size()==4&&permanentGroups.at(child).parent==parent&&
                groupDescendants({copied}).size()==2&&hierarchicalMembers({copied}).size()==4,"hierarchy restored subtree");
            const auto container=createPermanentContainer();
            require(container.isNotEmpty()&&permanentGroups.at(container).container&&permanentGroups.at(container).members.empty(),"performance empty container");
            require(changeGroupParent(parent,container)&&hierarchicalMembers({container}).size()==4,"performance attach subtree");
            {
                const auto before=captureArrangement().signature;
                require(setGroupAudition(child,false),"audition child solo");
                const auto mask=owner.audioEngine.getGroupAudition();
                require(mask&&mask->audioIds.size()==2&&mask->audioIds.count(regions[2].id)&&!mask->audioIds.count(regions[0].id),"audition child mask");
                require(setGroupAudition(parent,false)&&owner.audioEngine.getGroupAudition()->audioIds.size()==4,"audition additive parent");
                require(setGroupAudition(child,true)&&isolationMode&&owner.audioEngine.getGroupAudition()->audioIds.size()==2,"audition isolation");
                require(captureArrangement().signature==before,"audition never changes project");
                clearGroupAudition();
                require(!owner.audioEngine.getGroupAudition()&&captureArrangement().signature==before,"audition exact restore");
                // Dedicated engine: two simultaneous sources on one track.
                AudioEngine auditionEngine;
                auto left=regions[0],right=regions[2];
                left.startSeconds=right.startSeconds=0.;left.lengthSeconds=right.lengthSeconds=.1;
                left.clipGain=right.clipGain=1.f;left.muted=right.muted=false;
                left.offsetSeconds=right.offsetSeconds=0.;left.fadeInSeconds=right.fadeInSeconds=0.;
                left.fadeOutSeconds=right.fadeOutSeconds=0.;
                require(auditionEngine.replaceArrangementAudioClips(0,{left,right}),"audition audio fixture");
                juce::AudioBuffer<float> all(2,2048),one(2,2048),restored(2,2048);
                require(auditionEngine.renderOfflineForTesting(all,48000,128),"audition baseline render");
                auto single=std::make_shared<AudioEngine::GroupAuditionMask>();single->audioIds.insert(left.id);
                auditionEngine.setGroupAudition(single);
                require(auditionEngine.renderOfflineForTesting(one,48000,128),"audition filtered render");
                auditionEngine.setGroupAudition({});
                require(auditionEngine.renderOfflineForTesting(restored,48000,128),"audition restored render");
                double difference=0.,error=0.;
                for(int i=0;i<2048;++i){difference+=std::abs(all.getSample(0,i)-one.getSample(0,i));error+=std::abs(all.getSample(0,i)-restored.getSample(0,i));}
                require(difference>1.&&error<.01,"audition acoustic filtering and restoration");
                // Single constant signal, to isolate the actual gain transition
                // from source transients, crossfades and waveform interpolation.
                AudioEngine transitionEngine;
                auto constant=left;constant.id="audition-transition";
                constant.startSeconds=0.;constant.lengthSeconds=.25;constant.sourceSampleRate=48000.;
                auto constantSource=std::make_shared<juce::AudioBuffer<float>>(2,12000);
                for(int ch=0;ch<2;++ch)for(int i=0;i<12000;++i)constantSource->setSample(ch,i,.25f);
                constant.sourceBuffer=constantSource;
                constant.trimStartFraction=0.;constant.trimEndFraction=1.;constant.offsetSeconds=0.;
                constant.envelopeLengthSeconds=0.;constant.clipGain=1.f;constant.clipPan=0.f;
                constant.gainAutomation.reset();constant.panAutomation.reset();constant.reverse=false;constant.pitchSemitones=0.;constant.warp={};constant.spectralCache.reset();
                require(transitionEngine.replaceArrangementAudioClips(0,{constant}),"audition transition fixture");
                juce::AudioBuffer<float> baseline(2,4096),transition(2,4096),macro(2,4096);
                require(transitionEngine.renderOfflineForTesting(baseline,48000,128),"audition transition baseline");
                auto toggle=[](AudioEngine& engine,int offset,void*){
                    if(offset==512)engine.setGroupAudition(std::make_shared<AudioEngine::GroupAuditionMask>());
                    if(offset==2048)engine.setGroupAudition({});
                };
                require(transitionEngine.renderOfflineForTesting(transition,48000,128,true,toggle,nullptr),"audition transition render");
                const float reference=baseline.getSample(0,511);
                require(std::abs(reference)>.01f,"audition transition nonzero fixture");
                require(std::abs(transition.getSample(0,512)-reference)<std::abs(reference)*.02f,"audition smooth mute onset");
                require(std::abs(transition.getSample(0,800))<1.e-5f,"audition mute settled");
                require(std::abs(transition.getSample(0,2048))<std::abs(reference)*.02f,"audition smooth restore onset");
                require(std::abs(transition.getSample(0,2400)-baseline.getSample(0,2400))<1.e-5f,"audition restore settled");
                auto preview=[](AudioEngine& engine,int offset,void*){
                    if(offset==512){
                        auto map=std::make_shared<AudioEngine::GroupMacroPreview>();
                        (*map)["audition-transition"]={true,true,.25f,.5f};engine.setGroupMacroPreview(map);
                    }
                    if(offset==2048)engine.setGroupMacroPreview({});
                };
                require(transitionEngine.renderOfflineForTesting(macro,48000,128,true,preview,nullptr),"macro smoothed acoustic render");
                require(std::abs(macro.getSample(0,512)-reference)<std::abs(reference)*.02f,"macro smooth onset");
                require(std::abs(macro.getSample(0,1900)-baseline.getSample(0,1900)*.125f)<.002f,"macro smoothed gain pan left");
                require(std::abs(macro.getSample(1,1900)-baseline.getSample(1,1900)*.25f)<.002f,"macro smoothed gain pan right");
                require(std::abs(macro.getSample(0,4095)-baseline.getSample(0,4095))<.001f,"macro preview cancellation settles");
                AudioEngine::InstrumentAuditionTransition instrumentTransition;
                juce::AudioBuffer<float> bus(2,128);
                auto fill=[&](float value){for(int ch=0;ch<2;++ch)for(int i=0;i<128;++i)bus.setSample(ch,i,value);};
                fill(.25f);instrumentTransition.process(bus,128,48000.,0,0);
                fill(0.f);instrumentTransition.process(bus,128,48000.,128,1);
                require(std::abs(bus.getSample(0,0)-.25f)<1.e-6f&&bus.getSample(0,127)<.125f,"instrument audition continuity");
                fill(0.f);instrumentTransition.process(bus,128,48000.,256,1);
                require(std::abs(bus.getSample(0,127))<1.e-6f,"instrument audition decay");
                fill(.25f);instrumentTransition.process(bus,128,48000.,384,2);
                require(std::abs(bus.getSample(0,0))<1.e-6f,"instrument resume continuity");
                fill(.25f);instrumentTransition.process(bus,128,48000.,512,2);
                require(std::abs(bus.getSample(0,127)-.25f)<1.e-6f,"instrument resume settled");
                {
                    // In the fast test, map each second of the same sequence to
                    // one block. Keep the 48 kHz renderer and 240-frame ramps.
                    // Only the actual endurance run is paced for 3600 seconds.
                    const bool paced=juce::SystemStats::getEnvironmentVariable("LIBERTY_GROUP_SOAK","0")=="1";
                    const int unit=paced?48000:256;
                    AudioEngine soakEngine;
                    auto sharedSource=std::make_shared<juce::AudioBuffer<float>>(1,60*unit);
                    for(int i=0;i<sharedSource->getNumSamples();++i)sharedSource->setSample(0,i,.02f);
                    std::vector<AudioClip> soakClips;
                    auto mask=std::make_shared<AudioEngine::GroupAuditionMask>();
                    for(int i=0;i<61;++i){
                        auto clip=constant;clip.id="soak-"+juce::String(i);
                        clip.startSeconds=(i*60*unit)/48000.;clip.lengthSeconds=(60*unit)/48000.;
                        clip.sourceBuffer=sharedSource;soakClips.push_back(clip);
                        if(i%2==0)mask->audioIds.insert(clip.id);
                    }
                    require(soakEngine.replaceArrangementAudioClips(0,soakClips),"soak arrangement fixture");
                    juce::AudioBuffer<float> scratch(2,paced?256:3600*unit);
                    struct SoakCheck {
                        std::shared_ptr<const AudioEngine::GroupAuditionMask> selection;
                        const juce::AudioBuffer<float>& output;
                        int unit;
                        int blocks=0,muted=0,ramps=0,errors=0;
                        void inspect(int start){
                            // Only a continuous odd-numbered clip ramps when
                            // the mask toggles. A new clip starts at its target.
                            const bool odd=(start/(unit*60))%2!=0;
                            const bool silent=odd&&(start/(unit*16))%2!=0;
                            const bool ramp=odd&&start%(unit*16)==0;
                            ++blocks;
                            if(silent)++muted;
                            if(ramp)++ramps;
                            const auto base=output.getNumSamples()==256?0:start;
                            const auto* left=output.getReadPointer(0,base);
                            const auto* right=output.getReadPointer(1,base);
                            for(int i=0;i<256;++i){
                                const double fraction=ramp&&i<240?(i+1)/240.:1.;
                                const double expected=.02*(silent?1.-fraction:fraction);
                                if(!std::isfinite(left[i])||!std::isfinite(right[i])||
                                   std::abs(left[i]-expected)>1.e-5||std::abs(right[i]-expected)>1.e-5){
                                    if(!errors)std::fprintf(stderr,"group_audio_error,frame=%d,expected=%.9f,left=%.9f,right=%.9f\n",
                                        start+i,expected,double(left[i]),double(right[i]));
                                    ++errors;
                                }
                            }
                        }
                    } check{mask,scratch,unit};
                    auto switchMask=[](AudioEngine& engine,int offset,void* ctx){
                        auto& state=*static_cast<SoakCheck*>(ctx);
                        if(offset)state.inspect(offset-256);
                        if(offset%(state.unit*16)==0)
                            engine.setGroupAudition((offset/(state.unit*16))%2?state.selection:std::shared_ptr<const AudioEngine::GroupAuditionMask>{});
                    };
                    require(soakEngine.renderOfflineForTesting(scratch,48000,256,true,switchMask,&check,paced?3600:0),
                            "group stereo callback sequence");
                    check.inspect(3600*unit-256);
                    std::fprintf(stderr,"%s,blocks=%d,audible=%d,muted=%d,stereo_errors=%d,ramps=%d,stereo_frames=%d\n",
                                 paced?"group_soak_audio":"group_fast_audio",check.blocks,check.blocks-check.muted,
                                 check.muted,check.errors,check.ramps,check.blocks*256);
                    require(check.blocks==(paced?675000:3600)&&check.muted==(paced?168000:896)&&
                            check.ramps==105&&check.errors==0,"group stereo levels, mask and full ramps");
                }
            }
            require(!changeGroupParent(container,child),"performance container cycle rejection");
            require(editPermanentGroup(56,{},0,container)&&lockedMember(audioGroupKey(regions[2].id)),"performance container inherited lock");
            require(!changeGroupParent(child,{}),"performance locked reparent refusal");
            require(editPermanentGroup(56,{},0,container),"performance container unlock");
            const auto containerFile=directory.getChildFile("Hierarchy-container.liberty");
            require(owner.saveProjectToFile(containerFile)&&owner.loadProjectFromFile(containerFile),"performance container project roundtrip");
            require(permanentGroups.at(container).container&&permanentGroups.at(container).members.empty()&&
                permanentGroups.at(parent).parent==container&&hierarchicalMembers({container}).size()==4,"performance container restored");
            require(selectPermanentIds({container})&&applyGroupClipOperation(10),"performance container duplicate");
            const auto duplicateRoots=selectedPermanentGroups();
            require(duplicateRoots.size()==1&&permanentGroups.at(*duplicateRoots.begin()).container&&
                hierarchicalMembers(duplicateRoots).size()==4,"performance duplicate container subtree");
            require(undoArrangement(false)&&permanentGroups.size()==5,"performance container undo copy");
            require(undoArrangement(true)&&permanentGroups.size()==8,"performance container redo copy");
            {
                const auto original=permanentGroups;
                for(int i=0;i<512;++i){
                    PermanentClipGroup folder;folder.name="Stress "+juce::String(i);folder.container=true;folder.parent=container;
                    permanentGroups.emplace(juce::Uuid().toString(),std::move(folder));
                }
                const auto tree=visiblePermanentGroupTree({});
                require(tree.size()==520,"performance large tree");
                require(groupDescendants({container}).size()==515,"performance large subtree");
                const auto folded=visiblePermanentGroupTree({container});
                require(folded.size()==6,"performance large tree collapsed");
                permanentGroups=original;rebuildGroupIndex();
                for(int total:{1000,2000,4000}){
                    const auto start=std::chrono::steady_clock::now();
                    for(int i=(int)original.size();i<total;++i){
                        PermanentClipGroup folder;folder.name="Stress "+juce::String(i);folder.container=true;folder.parent=container;
                        permanentGroups.emplace("hierarchy-stress-"+juce::String(i),std::move(folder));
                    }
                    rebuildGroupIndex();
                    require(visiblePermanentGroupTree({}).size()==(size_t)total,"control stress hierarchy size");
                    require(visiblePermanentGroupTree({container}).size()==6,"control stress collapsed size");
                    require(groupDescendants({container}).size()==(size_t)(total-5),"control stress descendants");
                    juce::XmlElement snapshot("Project");savePermanentGroups(snapshot);
                    const auto serialised=snapshot.toString();const auto parsed=juce::XmlDocument::parse(serialised);
                    require(parsed!=nullptr,"control stress XML parse");loadPermanentGroups(*parsed);
                    require(permanentGroups.size()==(size_t)total&&groupDescendants({container}).size()==(size_t)(total-5),"control stress XML roundtrip");
                    const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                    std::fprintf(stderr,"group_hierarchy_stress,%d,%.3f,%d\n",total,ms,(int)serialised.getNumBytesAsUTF8());
                    const auto idleStart=std::chrono::steady_clock::now();
                    for(int tick=0;tick<900;++tick)pollPermanentGroupMacroMidi();
                    const double idleMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-idleStart).count();
                    std::fprintf(stderr,"group_macro_idle_poll,%d,900,%.3f\n",total,idleMs);
                    permanentGroups=original;rebuildGroupIndex();
                }
            }
            {PermanentGroupManager manager(this);require(manager.layoutValid(),"performance container layout");}
            {
                const auto initial=permanentGroups.size();
                const auto model=factoryGroupStructure(2);require(model!=nullptr,"preset factory");
                const auto root=importGroupStructure(*model);
                require(root.isNotEmpty()&&groupDescendants({root}).size()==7&&hierarchicalMembers({root}).empty(),"preset empty hierarchy");
                const auto exported=exportGroupStructure(root);require(exported!=nullptr,"preset export");
                const auto parsed=juce::XmlDocument::parse(exported->toString());require(parsed!=nullptr,"preset XML parse");
                const auto imported=importGroupStructure(*parsed);
                require(imported.isNotEmpty()&&imported!=root&&groupDescendants({imported}).size()==7,"preset fresh IDs");
                const auto reexport=exportGroupStructure(imported);
                require(reexport&&reexport->toString()==exported->toString(),"preset structure equivalence");
                require(permanentGroups.size()==initial+14,"preset group counts");
                require(undoArrangement(false)&&permanentGroups.size()==initial+7,"preset atomic undo");
                require(undoArrangement(true)&&permanentGroups.size()==initial+14,"preset atomic redo");
                auto invalid=factoryGroupStructure(1);
                invalid->getFirstChildElement()->setAttribute("parent",0);
                require(importGroupStructure(*invalid).isEmpty()&&permanentGroups.size()==initial+14,"preset invalid parent rejected");
                const auto presetFile=directory.getChildFile("Group-structure-final.liberty");
                require(owner.saveProjectToFile(presetFile)&&owner.loadProjectFromFile(presetFile),"preset project roundtrip");
                require(groupDescendants({imported}).size()==7&&hierarchicalMembers({imported}).empty(),"preset restored structure");
                {PermanentGroupManager manager(this);require(manager.layoutValid(),"preset manager layout");}
            }
        }
        return true;
    }catch(const std::exception& e){std::fprintf(stderr,"ArrangementToolsSmoke: %s\n",e.what());return false;}
}

void moveSelectedGroup(double delta){
        if(selectionLocked())return;
        std::vector<double> origins;for(const auto& entry:groupOrigins)origins.push_back(entry.second);for(const auto& entry:audioOrigins)origins.push_back(entry.second);
        const double shift=LibertyMidiClipEditing::clampGroupShift(origins,delta);
        auto move=[&](auto& clips){for(auto& clip:clips){const auto it=groupOrigins.find(clip.id);if(it!=groupOrigins.end())clip.startSeconds=it->second+shift;}};
        move(midiClips);move(instrumentClips);
        for(int t=0;t<owner.getAudioTrackCount();++t){auto clips=owner.audioEngine.getArrangementAudioClips(t);bool changed=false;
            for(auto& c:clips){const auto it=audioOrigins.find({t,c.id});if(it!=audioOrigins.end()){c.startSeconds=it->second+shift;changed=true;}}
            if(changed&&owner.audioEngine.replaceArrangementAudioClips(t,clips))refreshAudio(t);
        }
        syncPlayback();repaint();owner.repaint();
}
