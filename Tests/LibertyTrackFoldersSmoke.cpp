#include "LibertyTrackFolders.h"
#include "LibertyTrackFolderDuplication.h"
#include <iostream>
using namespace LibertyTrackFolders;
int main()
{
    Model m;
    auto a=m.create("Drums"), b=m.create("Synths");
    if(a.isEmpty()||b.isEmpty()||a==b||m.create(" ").isNotEmpty()) return 1;
    TrackKey audio{0,0}, midi{1,0}, inst{2,0};
    if(!m.assign(a,audio,2,1,2)||!m.assign(a,midi,2,1,2)||!m.assign(a,inst,2,1,2)) return 2;
    if(m.assign(a,{2,99},2,1,2)||!m.assign(a,inst,2,1,2)||m.find(a)->members.size()!=3) return 3;
    if(!m.assign(b,inst,2,1,2)||m.folderFor(inst)!=b||m.find(a)->members.size()!=2) return 4;
    if(!(fromLogical(3,2,1,2)==inst)||toLogical(inst,4,2,2)!=6) return 5;
    if(!m.rename(b,"Keys")||m.rename(b," ")) return 6;
    juce::XmlElement project("Project"); m.write(project);
    auto* root=project.getChildByName("TrackFolders");
    auto* duplicate=root->getFirstChildElement()->createNewChildElement("Member");
    duplicate->setAttribute("kind",2); duplicate->setAttribute("lane",99);
    Model restored; restored.read(root,2,1,2);
    if(restored.all().size()!=2||restored.folderFor(midi)!=a||restored.folderFor(inst)!=b||
       restored.find(b)->name!="Keys"||restored.find(a)->members.size()!=2) return 7;
    if(!restored.detach(midi)||restored.folderFor(midi).isNotEmpty()||!restored.erase(a)||
       restored.folderFor(audio).isNotEmpty()||restored.folderFor(inst)!=b) return 8;
    const auto parent=restored.create("Parent");
    if(!restored.setParent(b,parent)||restored.setParent(parent,b))return 10;
    if(!restored.setColour(b,32)||!restored.setIcon(b,3)||!restored.setCollapsed(parent,true))return 11;
    auto rows=restored.visualRows({0,1,2,3,4},2,1,2);
    if(rows.size()!=5||rows.front().folder!=parent||std::any_of(rows.begin(),rows.end(),[](const auto& r){return r.logical==3;}))return 12;
    if(!restored.setCollapsed(parent,false))return 13;
    rows=restored.visualRows({0,1,2,3,4},2,1,2);
    if(rows.size()!=7||rows[0].folder!=parent||rows[1].folder!=b||rows[2].logical!=3||rows[2].depth!=2)return 14;
    if(!restored.setLocked(b,true)||restored.setColour(b,1)||restored.detach(inst))return 15;
    juce::XmlElement nested("Project");restored.write(nested);
    Model copy;copy.read(nested.getChildByName("TrackFolders"),2,1,2);
    if(!copy.find(b)||copy.find(b)->parent!=parent||copy.find(b)->colour!=32||copy.find(b)->icon!=3||!copy.find(b)->locked)return 16;
    if(!copy.setLocked(parent,true)||!copy.isTrackLocked(inst)||copy.setLocked(b,false)||copy.setParent(b,{}))return 17;
    if(!copy.undo()||copy.find(parent)->locked||!copy.redo()||!copy.find(parent)->locked)return 18;
    if(!copy.setLocked(parent,false)||!copy.setLocked(b,false))return 19;
    auto sibling=copy.create("Sibling");
    if(!copy.dropFolder(b,sibling,0)||copy.find(b)->parent!=sibling||copy.dropFolder(sibling,b,0))return 20;
    if(!copy.undo()||copy.find(b)->parent!=parent||!copy.redo()||copy.find(b)->parent!=sibling)return 21;
    if(!copy.dropFolder(b,parent,-1)||copy.find(b)->parent.isNotEmpty())return 22;
    if(!copy.setParent(b,sibling)||copy.canRedo())return 23;
    Model empty;const auto rootId=empty.create("Root"),childId=empty.create("Child");
    if(!empty.setParent(childId,rootId)||!empty.setColour(childId,12))return 24;
    const auto clone=empty.duplicateEmpty(rootId);
    if(clone.isEmpty()||clone==rootId||empty.all().size()!=4)return 25;
    int children=0;for(const auto& f:empty.all())if(f.parent==clone&&f.id!=childId&&f.colour==12)++children;
    if(children!=1||!empty.undo()||empty.find(clone)||!empty.redo()||!empty.find(clone))return 26;
    Model mixed;const auto folder=mixed.create("Mixed");
    if(!mixed.assign(folder,{0,0},1,1,1)||!mixed.assign(folder,{1,0},1,1,1)||!mixed.assign(folder,{2,0},1,1,1))return 27;
    DuplicationPlan plan;if(!mixed.planDuplication(folder,1,1,1,plan)||plan.tracks.size()!=3||plan.after!=std::array<int,3>{2,2,2}||mixed.duplicateEmpty(folder).isNotEmpty())return 28;
    juce::XmlElement snapshot("LibertyProject");snapshot.setAttribute("audioTrackCount",1);snapshot.setAttribute("midiTrackCount",1);snapshot.setAttribute("instrumentTrackCount",1);mixed.write(snapshot);
    auto* audioTrack=snapshot.createNewChildElement("Track");audioTrack->setAttribute("index",0);audioTrack->setAttribute("clipId","orig");
    auto* primary=audioTrack->createNewChildElement("PrimaryClipProperties");primary->setAttribute("id","orig");primary->setAttribute("gain",.5);
    auto* notes=snapshot.createNewChildElement("DynamicMidiClips");
    auto* mc=notes->createNewChildElement("Clip");mc->setAttribute("kind","midi");mc->setAttribute("lane",0);mc->setAttribute("id",4);mc->createNewChildElement("Note")->setAttribute("pitch",60);
    auto* ic=notes->createNewChildElement("Clip");ic->setAttribute("kind","instrument");ic->setAttribute("lane",0);ic->setAttribute("id",5);
    auto* insert=snapshot.createNewChildElement("DynamicInserts")->createNewChildElement("Plugin");
    insert->setAttribute("kind","instrument");insert->setAttribute("lane",0);insert->setAttribute("state","abc");
    const auto original=snapshot.toString();auto staged=stageProjectDuplication(snapshot,folder);
    if(!staged||snapshot.toString()!=original||staged->getIntAttribute("instrumentTrackCount")!=2)return 29;
    auto* copiedNotes=staged->getChildByName("DynamicMidiClips");
    if(copiedNotes->getNumChildElements()!=4||copiedNotes->getChildElement(2)->getIntAttribute("id")!=6||copiedNotes->getChildElement(2)->getIntAttribute("lane")!=1)return 30;
    auto* copiedInsert=staged->getChildByName("DynamicInserts")->getChildElement(1);
    if(!copiedInsert||copiedInsert->getStringAttribute("state")!="abc"||copiedInsert->getIntAttribute("lane")!=1)return 31;
    auto* groups=snapshot.createNewChildElement("PermanentClipGroups")->createNewChildElement("Group");
    groups->createNewChildElement("Member")->setAttribute("key","midi:4");
    if(stageProjectDuplication(snapshot,folder))return 32;
    groups->setAttribute("id","group-one");
    groups->createNewChildElement("Member")->setAttribute("key","midi:5");
    auto* macro=groups->createNewChildElement("Macros")->createNewChildElement("Macro");
    macro->setAttribute("slot",0);macro->setAttribute("value",.7);macro->setAttribute("midiCC",12);
    auto grouped=stageProjectDuplication(snapshot,folder);
    if(!grouped)return 33;
    auto* groupCopy=grouped->getChildByName("PermanentClipGroups")->getChildElement(1);
    if(!groupCopy||groupCopy->getStringAttribute("id")=="group-one"||groupCopy->getChildElement(0)->getStringAttribute("key")!="midi:6")return 34;
    const auto* macroCopy=groupCopy->getChildByName("Macros")->getChildElement(0);
    if(macroCopy->hasAttribute("midiCC")||macroCopy->getDoubleAttribute("value")!=.7)return 35;
    // Cross-boundary group must still fail closed.
    groups->createNewChildElement("Member")->setAttribute("key","midi:999");
    if(stageProjectDuplication(snapshot,folder))return 36;
    juce::XmlElement live("LibertyProject");
    live.setAttribute("audioTrackCount",4);live.setAttribute("midiTrackCount",1);live.setAttribute("instrumentTrackCount",1);
    if(!supportsLiveCheckpoint(live))return 37;
    auto* liveTrack=live.createNewChildElement("Track");liveTrack->setAttribute("loaded",true);
    if(supportsLiveCheckpoint(live))return 38;
    liveTrack->setAttribute("loaded",false);
    auto* livePlugin=live.createNewChildElement("DynamicInserts")->createNewChildElement("Plugin");
    livePlugin->setAttribute("kind","instrument");livePlugin->setAttribute("lane",0);livePlugin->setAttribute("identifier","test");
    if(supportsLiveCheckpoint(live))return 39;
    juce::MemoryBlock state("test",4);livePlugin->setAttribute("state",state.toBase64Encoding());
    if(!supportsLiveCheckpoint(live))return 40;
    live.createNewChildElement("DrumSampler");
    if(supportsLiveCheckpoint(live))return 41;
    Model nativeModel;const auto nr=nativeModel.create("Native"),nc=nativeModel.create("Sub");
    if(!nativeModel.setParent(nc,nr)||!nativeModel.assign(nr,{0,3},4,1,1)||!nativeModel.assign(nc,{0,0},4,1,1))return 42;
    DuplicationPlan nativePlan;std::vector<int> nativeSources;
    if(!nativeModel.planDuplication(nr,4,1,1,nativePlan)||!Model::nativeAudioSources(nativePlan,nativeSources)||
       nativeSources!=std::vector<int>{3,0})return 43;
    if(!nativeModel.assign(nc,{1,0},4,1,1)||!nativeModel.planDuplication(nr,4,1,1,nativePlan)||
       Model::nativeAudioSources(nativePlan,nativeSources)||nativeSources!=std::vector<int>{3,0})return 44;
    // Transaction cursor moves only after verified restoration. Divergent
    // edits discard redo, and missing checkpoints block both directions.
    {
        const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("liberty-transaction-history","");
        struct Cleanup {juce::File dir;~Cleanup(){dir.deleteRecursively();}} cleanup{dir};
        if(!dir.createDirectory().wasOk())return 45;
        const auto p=dir.getChildFile("project.bsmproj");
        auto a=dir.getChildFile("a"),b=dir.getChildFile("b"),c=dir.getChildFile("c"),d=dir.getChildFile("d");
        for(const auto& f:{a,b,c,d})if(!f.replaceWithText("checkpoint"))return 46;
        TransactionHistory h;
        if(!h.append({a,b,p,"A","B"})||!h.append({b,c,p,"B","C"})||h.position()!=2)return 47;
        if(h.candidate(false,p,"wrong")||h.candidate(true,p,"C")||
           h.acknowledge(false,p,"C","wrong")||h.position()!=2)return 48;
        if(!h.acknowledge(false,p,"C","B")||!h.acknowledge(false,p,"B","A")||
           h.position()!=0||h.candidate(false,p,"A"))return 49;
        if(!h.acknowledge(true,p,"A","B")||h.position()!=1)return 50;
        if(!h.append({b,d,p,"B","D"})||h.size()!=2||h.candidate(true,p,"D"))return 51;
        if(!h.acknowledge(false,p,"D","B")||!h.acknowledge(true,p,"B","D"))return 52;
        if(!d.deleteFile()||h.candidate(false,p,"D")||h.position()!=2)return 53;
        if(h.append({b,d,p,"B","D"})||h.position()!=2)return 54;
        h.clear();
        for(int n=0;n<40;++n)
            if(!h.append({a,b,p,juce::String(n),juce::String(n+1)}))return 55;
        if(h.size()!=TransactionHistory::capacity||h.position()!=h.size())return 56;
        if(!h.append({a,c,p,"external","new"})||h.size()!=1)return 57;
    }
    restored.read(nullptr,2,1,2);
    if(!restored.all().empty()) return 9;
    std::cout<<"Track folder metadata and XML regression passed\n";
    return 0;
}
