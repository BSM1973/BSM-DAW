#pragma once
#include "LibertyMusesDialogue.h"
namespace liberty::muses {
// Explicit collective mode, maximum three distinct partners. The lead
// remains the selected Muse; additional partners follow keyword evidence.
struct TeamPlan{std::array<Muse,3> members{};int size=0;};
// Exact tokens prevent incidental substrings ("raison" is not "son").
// Explicit names outrank topical vocabulary, while the selected lead stays first.
inline std::array<int,5> teamRoutingScores(juce::String question){
    const auto normalized=question.toLowerCase().replaceCharacters(utf8("àâäéèêëîïôöùûüç"),"aaaeeeeiioouuuc");
    juce::StringArray words;words.addTokens(normalized,utf8(" \t\r\n.,;:!?()[]{}-/\\\"'’…"),"");words.removeEmptyStrings();
    const std::array<const char*,5> names{{"luma","pulse","aria","atlas","nexus"}};
    const std::array<juce::StringArray,5> terms{{
        {"apprendre","expliquer","explication","formation","tutoriel","pedagogie"},
        {"rythme","rythmes","rythmique","groove","beat","batterie","tempo","velocite"},
        {"melodie","melodies","accord","accords","harmonie","tonalite","gamme","registre"},
        {"arrangement","structure","couplet","refrain","orchestration","transition","pistes"},
        {"synth","synthe","synthetiseur","reverb","reverberation","son","sons","sonore","sonorite","filtre","mix","mixage","compression","equalisation","egalisation","egaliseur","stereo"}
    }};
    std::array<int,5> scores{};
    for(size_t i=0;i<terms.size();++i){
        if(words.contains(names[i]))scores[i]+=100;
        for(const auto& term:terms[i])if(words.contains(term))++scores[i];
    }
    return scores;
}
inline bool validTeamPlan(const TeamPlan& plan)noexcept{
    if(plan.size<1||plan.size>3)return false;
    std::array<bool,5> seen{};
    for(int i=0;i<plan.size;++i){
        const auto id=size_t(plan.members[size_t(i)]);
        if(id>=seen.size()||seen[id])return false;
        seen[id]=true;
    }
    return true;
}
inline TeamPlan planTeam(Muse lead,juce::String question){
    TeamPlan plan;
    if(size_t(lead)>=5)lead=Muse::Luma;
    auto add=[&](Muse m){if(plan.size>=3)return;for(int i=0;i<plan.size;++i)if(plan.members[size_t(i)]==m)return;plan.members[size_t(plan.size++)]=m;};
    add(lead);
    auto scores=teamRoutingScores(std::move(question));scores[size_t(lead)]=0;
    for(int pass=0;pass<5&&plan.size<3;++pass){
        const auto it=std::max_element(scores.begin(),scores.end());
        if(*it<=0)break;const auto i=size_t(it-scores.begin());*it=0;add(Muse(i));
    }
    if(plan.size==1)add(lead==Muse::Luma?Muse::Atlas:Muse::Luma);
    return plan;
}
inline juce::String teamNames(const TeamPlan& plan){
    juce::String label;
    if(!validTeamPlan(plan))return label;
    for(int i=0;i<plan.size;++i){if(label.isNotEmpty())label+=" / ";label+=museName(plan.members[size_t(i)]);}
    return label;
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
    if(!validTeamPlan(plan)||question.isEmpty()){result.error=utf8("Discussion invalide.");return result;}
    for(int n=0;n<plan.size;++n){
        if(cancel.load()){result.cancelled=true;result.turns.clear();return result;}
        context.muse=plan.members[size_t(n)];
        // The current question stays intact even for the third speaker.
        context.followupMuse=!result.turns.empty();context.collectiveIndex=n;context.collectiveCount=plan.size;
        // Put all actual preceding contributions in one newest exchange.
        // This keeps long questions intact and avoids repeating them in history.
        auto memory=shared;
        if(!result.turns.empty()){
            if(memory.size()>=8)memory.erase(memory.begin());
            memory.push_back({question,collectiveSummary(result.turns)});
        }
        auto reply=ask(dialogueRequest(context,memory,question),cancel);
        if(reply.cancelled||cancel.load()){result.cancelled=true;result.turns.clear();return result;}
        if(reply.error.isNotEmpty()||reply.answer.isEmpty()){
            result.error=reply.error.isNotEmpty()?reply.error:utf8("Réponse locale vide.");break;
        }
        result.turns.push_back({context.muse,reply.answer.substring(0,300)});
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
