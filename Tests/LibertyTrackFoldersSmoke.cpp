#include "LibertyTrackFolders.h"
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
    restored.read(nullptr,2,1,2);
    if(!restored.all().empty()) return 9;
    std::cout<<"Track folder metadata and XML regression passed\n";
    return 0;
}
