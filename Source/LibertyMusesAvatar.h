#pragma once
#include "LibertyMusesLipSync.h"
#include <juce_gui_basics/juce_gui_basics.h>
namespace liberty::muses {
inline void drawMuseAvatar(juce::Graphics& g,juce::Rectangle<float> r,Muse id,Motion motion,FacePose pose,MouthCue cue={}){
        const auto c=juce::Colour(0xff000000u|identities[std::min(size_t(id),identities.size()-1)].colour);const auto center=r.getCentre();const float x=center.x,y=center.y;
        g.setColour(c.withAlpha(float(0.05+0.12*motion.glow)));g.fillEllipse(r);
        g.setColour(c.withAlpha(float(0.35+0.45*motion.glow)));g.drawEllipse(r.reduced(5),1.5f);
        juce::Path shell;
        switch(id){
            case Muse::Luma:shell.addRoundedRectangle(r.reduced(17),19.f);break;
            case Muse::Pulse:shell.startNewSubPath(x,y-38);shell.lineTo(x+33,y-19);shell.lineTo(x+33,y+19);shell.lineTo(x,y+38);shell.lineTo(x-33,y+19);shell.lineTo(x-33,y-19);shell.closeSubPath();break;
            case Muse::Aria:shell.startNewSubPath(x,y-38);shell.cubicTo(x+54,y-4,x+38,y+20,x,y+38);shell.cubicTo(x-38,y+20,x-54,y-4,x,y-38);shell.closeSubPath();break;
            case Muse::Atlas:shell.startNewSubPath(x,y-40);shell.lineTo(x+37,y);shell.lineTo(x,y+40);shell.lineTo(x-37,y);shell.closeSubPath();break;
            case Muse::Nexus:shell.startNewSubPath(x-23,y-33);shell.lineTo(x+23,y-33);shell.lineTo(x+38,y);shell.lineTo(x+23,y+33);shell.lineTo(x-23,y+33);shell.lineTo(x-38,y);shell.closeSubPath();break;
        }
        g.setColour(c.withAlpha(0.16f));g.fillPath(shell);g.setColour(c);g.strokePath(shell,juce::PathStrokeType(1.7f));
        auto face=juce::Rectangle<float>(x-24,y-12,48,30);g.setColour(juce::Colour(0xff0a131c));g.fillRoundedRectangle(face,8);g.setColour(c);g.drawRoundedRectangle(face,8,1);
        const float h=std::max(1.f,8.f*float(pose.eyes)),gaze=3.f*float(pose.gaze);
        const float eyeWidth=5.f+3.f*float(pose.width);
        g.fillRoundedRectangle(x-13+gaze,y-3-h*.5f,eyeWidth,h,2);
        g.fillRoundedRectangle(x+5+gaze,y-3-h*.5f,eyeWidth,h,2);
        const float brow=2.f*float(pose.brow);
        g.drawLine(x-15,y-9+brow,x-6,y-10-brow,1.1f);
        g.drawLine(x+5,y-10-brow,x+14,y-9+brow,1.1f);
        const auto geometry=mouthGeometry(cue);
        const float halfMouth=(4.f+4.f*float(pose.width))*(cue.shape==Viseme::Rest?1.f:geometry.width);
        const float opening=cue.shape==Viseme::Rest?float(pose.mouth):geometry.height;
        if(opening>.04f)g.fillEllipse(x-halfMouth,y+7,2*halfMouth,1.f+6.f*opening);
        else {juce::Path mouth;mouth.startNewSubPath(x-halfMouth,y+8);mouth.quadraticTo(x,y+8+5.f*float(pose.smile),x+halfMouth,y+8);g.strokePath(mouth,juce::PathStrokeType(1.4f));}
        for(int i=0;i<3;++i){g.setColour(c.withAlpha(0.35f+0.2f*float(i)));g.fillRoundedRectangle(x-10+8*i,y+26,5,2,1);}
    }
}
