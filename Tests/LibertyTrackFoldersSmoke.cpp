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
    restored.read(nullptr,2,1,2);
    if(!restored.all().empty()) return 9;
    std::cout<<"Track folder metadata and XML regression passed\n";
    return 0;
}
