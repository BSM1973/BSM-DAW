#pragma once
#include "LibertyMusesDialogue.h"
namespace liberty::muses {
// Explicit collective mode, maximum three distinct partners. The lead
// remains the selected Muse; additional partners follow keyword evidence.
struct TeamPlan{std::array<Muse,3> members{};int size=0;};
inline TeamPlan planTeam(Muse lead,juce::String question){
    TeamPlan plan;
    auto add=[&](Muse m){if(plan.size>=3)return;for(int i=0;i<plan.size;++i)if(plan.members[size_t(i)]==m)return;plan.members[size_t(plan.size++)]=m;};
    add(lead);
    const auto q=question.toLowerCase();
    const std::array<juce::StringArray,5> terms{{
        {"apprendre","expliquer","formation","tutoriel","luma"},
        {"rythme","groove","beat","batterie","pulse"},
        {utf8("mélodie"),"accord",utf8("harmonie"),"tonalite",utf8("tonalité"),"aria"},
        {"arrangement","structure","couplet","refrain","atlas"},
        {"synth",utf8("réverb"),"son","filtre","nexus"}
    }};
    std::array<int,5> scores{};
    for(size_t i=0;i<terms.size();++i)for(const auto& term:terms[i])if(q.contains(term))++scores[i];
    for(int pass=0;pass<5&&plan.size<3;++pass){
        const auto it=std::max_element(scores.begin(),scores.end());
        if(*it<=0)break;const auto i=size_t(it-scores.begin());*it=0;add(Muse(i));
    }
    // A collective discussion always has a second perspective, even
    // when the question does not contain a routing keyword.
    if(plan.size==1)add(lead==Muse::Luma?Muse::Atlas:Muse::Luma);
    return plan;
}
struct TeamTurn{Muse speaker=Muse::Luma;juce::String answer;};
struct TeamResult{std::vector<TeamTurn> turns;juce::String error;bool cancelled=false;};
// Store a collective answer as one exchange, not three duplicate questions.
inline juce::String collectiveSummary(const std::vector<TeamTurn>& turns){
    juce::String summary;
    for(size_t i=0;i<turns.size()&&i<3;++i){
        if(summary.isNotEmpty())summary+="\n";
        summary+=museName(turns[i].speaker)+" : "+turns[i].answer.substring(0,300);
    }
    return summary.substring(0,1000);
}
template<class Ask> TeamResult runTeam(DialogueContext context,const TeamPlan& plan,
    std::vector<DialogueTurn> shared,juce::String question,const std::atomic<bool>& cancel,Ask ask){
    TeamResult result;question=question.trim().substring(0,2400);
    if(plan.size<1||plan.size>3||question.isEmpty()){result.error=utf8("Discussion invalide.");return result;}
    juce::String previous;
    for(int n=0;n<plan.size;++n){
        if(cancel.load()){result.cancelled=true;result.turns.clear();return result;}
        context.muse=plan.members[size_t(n)];
        // The current question stays intact even for the third speaker.
        context.followupMuse=previous.isNotEmpty();
        auto reply=ask(dialogueRequest(context,shared,question),cancel);
        if(reply.cancelled||cancel.load()){result.cancelled=true;result.turns.clear();return result;}
        if(reply.error.isNotEmpty()||reply.answer.isEmpty()){
            result.error=reply.error.isNotEmpty()?reply.error:utf8("Réponse locale vide.");break;
        }
        result.turns.push_back({context.muse,reply.answer.substring(0,300)});
        previous=museName(context.muse)+" : "+reply.answer;
        if(shared.size()>=8)shared.erase(shared.begin());
        shared.push_back({question,previous.substring(0,300)});
    }
    return result;
}
// UI-only ordered playback queue. Cancellation discards every unspoken turn.
class TeamSpeechQueue{
public:
    void assign(const std::vector<TeamTurn>& turns){pending=turns;nextIndex=0;}
    void clear(){pending.clear();nextIndex=0;}
    bool empty()const{return nextIndex>=pending.size();}
    std::optional<TeamTurn> next(){if(empty())return {};return pending[nextIndex++];}
private:std::vector<TeamTurn> pending;size_t nextIndex=0;
};
}
