#include "LibertyDeferredUi.h"
#include "MainComponent.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include <memory>
namespace{
using Dict=std::map<juce::String,juce::String>;
const Dict enToFr={
{"AUDIO SETTINGS",juce::String::fromUTF8("RÉGLAGES AUDIO")},{"BROWSER","NAVIGATEUR"},{"PROJECT","PROJET"},{"ARRANGE","ARRANGEMENT"},{"MIXCONSOLE","CONSOLE DE MIXAGE"},{"PERFORM","PERFORMANCE"},{"AI MUSIC","IA MUSICALE"},{"CLOSE","FERMER"},{"CLEAR MIDI","EFFACER MIDI"},{"GENERATE",juce::String::fromUTF8("GÉNÉRER")},{"CHORDS","ACCORDS"},{"DRUMMER","BATTERIE"},{"BASS","BASSE"},{"GUITAR RIFF","RIFF GUITARE"},{"SOLO","SOLO"},{"HUMANIZE","HUMANISER"},{"VARIATION","VARIATION"},{"HARMONIZE","HARMONISER"},{"CHORD TRACK","PISTE D'ACCORDS"},{"RENDER TO AUDIO","CONVERTIR EN AUDIO"},{"ARPEGGIATE",juce::String::fromUTF8("ARPÉGER")},{"COUNTER MELODY",juce::String::fromUTF8("CONTRE-MÉLODIE")},{"GROOVE MUTATOR","VARIATION DE GROOVE"},{"SMART FILL","FILL INTELLIGENT"},{"SMART VOICING","VOICING INTELLIGENT"},{"ENERGY UP",juce::String::fromUTF8("AUGMENTER L'ÉNERGIE")},{"ENERGY DOWN",juce::String::fromUTF8("RÉDUIRE L'ÉNERGIE")},{"VARIATION PACK","PACK DE VARIATIONS"},{"BUILD SONG","CONSTRUIRE LE MORCEAU"},{"SHORT SONG","MORCEAU COURT"},{"MAKE INTRO",juce::String::fromUTF8("CRÉER INTRO")},{"MAKE CHORUS",juce::String::fromUTF8("CRÉER REFRAIN")},{"MAKE BRIDGE",juce::String::fromUTF8("CRÉER PONT")},{"ANALYSE IDEA",juce::String::fromUTF8("ANALYSER L'IDÉE")},{"SMART DEVELOP",juce::String::fromUTF8("DÉVELOPPEMENT INTELLIGENT")},{"TRANSITION","TRANSITION"},{"BREAKDOWN","BREAKDOWN"},{"CLIMAX","CLIMAX"},{"AI COMPOSER 2","COMPOSITEUR IA 2"},{"CLOSE COMPOSER","FERMER COMPOSITEUR"},{"GENERATE SECTION",juce::String::fromUTF8("GÉNÉRER LA SECTION")},{"FULL","COMPLET"},{"MELODY",juce::String::fromUTF8("MÉLODIE")},{"RIFF","RIFF"},{"MINOR","MINEUR"},{"MAJOR","MAJEUR"},{"PENTATONIC MINOR","PENTATONIQUE MINEURE"},{"COMPLEXITY",juce::String::fromUTF8("COMPLEXITÉ")},{"ENERGY",juce::String::fromUTF8("ÉNERGIE")},{"HUMAN FEEL","TOUCHE HUMAINE"},{"FILES","FICHIERS"},{"AUDIO","AUDIO"},{"MIDI","MIDI"},{"PRESETS","PRESETS"},{"PLUGINS","PLUGINS"},{"HOME","ACCUEIL"},{"FAVORITES","FAVORIS"},{"MIXER","MIXEUR"},{"RESET WARP",juce::String::fromUTF8("RÉINITIALISER WARP")},{"Beats","Rythme"},{"Tones","Tons"},{"Texture","Texture"},{"Re-Pitch","Re-Pitch"},{"Complex","Complexe"},{"RECORD TO ARRANGE","ENREGISTRER VERS ARRANGEMENT"},{"INSTRUMENT","INSTRUMENT"},{"STYLE","STYLE"},{"MOOD","AMBIANCE"},{"DARK","SOMBRE"},{"BRIGHT","LUMINEUX"},{"TENSE","TENDU"},{"EPIC",juce::String::fromUTF8("ÉPIQUE")},{"MELANCHOLIC",juce::String::fromUTF8("MÉLANCOLIQUE")},{"AGGRESSIVE","AGRESSIF"},{"DREAMY","ONIRIQUE"},{"ROCK","ROCK"},{"METAL","METAL"},{"FUNK","FUNK"},{"BLUES","BLUES"},{"AMBIENT","AMBIENT"},{"CINEMATIC",juce::String::fromUTF8("CINÉMATIQUE")},{"ELECTRONIC",juce::String::fromUTF8("ÉLECTRONIQUE")},
{"TOOLS","OUTILS"},{"LIBERTY TOOLS","OUTILS LIBERTY"},{"SELECT",juce::String::fromUTF8("SÉLECTION")},{"DRAW","DESSINER"},{"SPLIT","COUPER"},{"ERASE","EFFACER"},{"RESIZE","REDIMENSIONNER"},{"STRETCH",juce::String::fromUTF8("ÉTIRER")},{"VELOCITY",juce::String::fromUTF8("VÉLOCITÉ")},{"MARQUEE",juce::String::fromUTF8("SÉLECTION CADRE")},{"MUTE","MUET"},
// Step Sequencer and musical timing terminology.
{"DOTTED",juce::String::fromUTF8("POINTÉE")},{"Dotted",juce::String::fromUTF8("Pointée")},{"dotted",juce::String::fromUTF8("pointée")},
{"TRIPLET","TRIOLET"},{"Triplet","Triolet"},{"triplet","triolet"},
{"STRAIGHT","BINAIRE"},{"Straight","Binaire"},
{"SWING","SWING"},{"GATE",juce::String::fromUTF8("DURÉE")},{"PROBABILITY",juce::String::fromUTF8("PROBABILITÉ")},
{"RATCHET",juce::String::fromUTF8("RÉPÉTITIONS")},{"OCTAVE","OCTAVE"},{"TRANSPOSE","TRANSPOSER"},
{"STEP","PAS"},{"STEPS","PAS"},{"PATTERN","MOTIF"},{"PATTERNS","MOTIFS"},
{"DIRECTION","SENS"},{"FORWARD","AVANT"},{"REVERSE",juce::String::fromUTF8("ARRIÈRE")},
{"PING PONG","ALLER-RETOUR"},{"RANDOM",juce::String::fromUTF8("ALÉATOIRE")},
{"LOOP","BOUCLE"},{"LOOP ON","BOUCLE ACTIVE"},{"LOOP OFF","BOUCLE INACTIVE"},
{"PLAY","LECTURE"},{"STOP",juce::String::fromUTF8("ARRÊT")},{"RECORD","ENREGISTRER"},
{"SEND MIDI","ENVOYER MIDI"},{"DRAG MIDI","GLISSER MIDI"},
{"CREATE PATTERN",juce::String::fromUTF8("CRÉER UN MOTIF")},{"NEW PATTERN","NOUVEAU MOTIF"},
{"RATE","VITESSE"},{"LENGTH","LONGUEUR"},{"SYNC","SYNCHRO"},
{"COPY","COPIER"},{"PASTE","COLLER"},{"DELETE","SUPPRIMER"},
{"CLEAR","EFFACER"},{"SAVE","ENREGISTRER"},{"LOAD","CHARGER"},
{"UNDO","ANNULER"},{"REDO",juce::String::fromUTF8("RÉTABLIR")}};
juce::String translateExact(const juce::String& s, bool french)
{
    // Upgrade labels created before the French accent corrections.
    static const Dict legacyFrench = {
        {"REGLAGES AUDIO",juce::String::fromUTF8("RÉGLAGES AUDIO")},
        {"GENERER",juce::String::fromUTF8("GÉNÉRER")},
        {"ARPEGER",juce::String::fromUTF8("ARPÉGER")},
        {"CONTRE-MELODIE",juce::String::fromUTF8("CONTRE-MÉLODIE")},
        {"AUGMENTER L'ENERGIE",juce::String::fromUTF8("AUGMENTER L'ÉNERGIE")},
        {"REDUIRE L'ENERGIE",juce::String::fromUTF8("RÉDUIRE L'ÉNERGIE")},
        {"CREER INTRO",juce::String::fromUTF8("CRÉER INTRO")},
        {"CREER REFRAIN",juce::String::fromUTF8("CRÉER REFRAIN")},
        {"CREER PONT",juce::String::fromUTF8("CRÉER PONT")},
        {"ANALYSER L'IDEE",juce::String::fromUTF8("ANALYSER L'IDÉE")},
        {"DEVELOPPEMENT INTELLIGENT",juce::String::fromUTF8("DÉVELOPPEMENT INTELLIGENT")},
        {"MELODIE",juce::String::fromUTF8("MÉLODIE")},
        {"COMPLEXITE",juce::String::fromUTF8("COMPLEXITÉ")},
        {"ENERGIE",juce::String::fromUTF8("ÉNERGIE")},
        {"EPIQUE",juce::String::fromUTF8("ÉPIQUE")},
        {"MELANCOLIQUE",juce::String::fromUTF8("MÉLANCOLIQUE")},
        {"CINEMATIQUE",juce::String::fromUTF8("CINÉMATIQUE")},
        {"ELECTRONIQUE",juce::String::fromUTF8("ÉLECTRONIQUE")},
        {"SELECTION",juce::String::fromUTF8("SÉLECTION")},
        {"SELECTION CADRE",juce::String::fromUTF8("SÉLECTION CADRE")},
        {"ETIRER",juce::String::fromUTF8("ÉTIRER")},
        {"VELOCITE",juce::String::fromUTF8("VÉLOCITÉ")},
        {"REINITIALISER WARP",juce::String::fromUTF8("RÉINITIALISER WARP")}
    };
    if (french)
    {
        if (auto it = enToFr.find(s); it != enToFr.end()) return it->second;
        if (auto it = legacyFrench.find(s); it != legacyFrench.end()) return it->second;
        return s;
    }
    for (const auto& entry : enToFr)
        if (entry.second == s) return entry.first;
    return s;
}
void translateTree(juce::Component&c,bool french,juce::Component*skip){if(&c!=skip){if(auto*b=dynamic_cast<juce::Button*>(&c)){auto old=b->getButtonText();auto t=translateExact(old,french);if(t!=old)b->setButtonText(t);}if(auto*l=dynamic_cast<juce::Label*>(&c)){auto old=l->getText();auto t=translateExact(old,french);if(t!=old)l->setText(t,juce::dontSendNotification);}}
for(int i=0;i<c.getNumChildComponents();++i)if(auto*ch=c.getChildComponent(i))translateTree(*ch,french,skip);c.repaint();}
class Controller:private juce::Timer{public:explicit Controller(MainComponent&o):owner(o){language.addItem("English",1);language.addItem(juce::String::fromUTF8("Français"),2);auto f=file();auto v=f.existsAsFile()?f.loadFileAsString().trim():juce::String::fromUTF8("Français");language.setSelectedId((v=="English")?1:2,juce::dontSendNotification);language.onChange=[this]{apply(true);};owner.addAndMakeVisible(language);startTimerHz(2);apply(false);}~Controller(){shutdown();}void shutdown(){stopTimer();language.setVisible(false);}private:juce::File file()const{return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("BSM").getChildFile("Liberty").getChildFile("Language.txt");}void apply(bool save){bool fr=language.getSelectedId()==2;translateTree(owner,fr,&language);language.setTooltip(fr?"Langue de l'interface Liberty":"Liberty interface language");if(save){auto f=file();f.getParentDirectory().createDirectory();f.replaceWithText(fr?juce::String::fromUTF8("Français"):juce::String("English"));}}void timerCallback()override{int x=448;language.setBounds(x,8,104,26);language.toFront(false);apply(false);}MainComponent&owner;juce::ComboBox language;};
std::map<MainComponent*,std::unique_ptr<Controller>>cs;class Boot:private juce::Timer{public:Boot(){startTimerHz(3);}~Boot(){shutdown();}void shutdown(){stopTimer();cs.clear();}private:void timerCallback()override{auto&d=juce::Desktop::getInstance();for(int i=0;i<d.getNumComponents();++i)if(auto*w=dynamic_cast<juce::DocumentWindow*>(d.getComponent(i)))if(auto*m=dynamic_cast<MainComponent*>(w->getContentComponent()))if(!cs.count(m)){cs.emplace(m,std::make_unique<Controller>(*m));stopTimer();return;}}};LibertyDeferredUi::Deferred<Boot> boot;}
void shutdownLibertyLanguageController(){boot->shutdown();}
