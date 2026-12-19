#include "LibertyDeferredUi.h"
#include "LibertyPrecisionUI.h"
#include "LibertyDAWEditions.h"
#include "LibertyNativeDeviceRegistry.h" // Compile native factory interface; none registered yet.
#include "LibertyObsidianMenuStyle.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <cstdlib>
#include <chrono>
#include <algorithm>
#include <vector>
#include <cstdio>
#if JUCE_MAC
 #include <ApplicationServices/ApplicationServices.h>
 #include <unistd.h>
#endif
#include "MainComponent.h"
#include "LibertyDesignSystem.h"
#include "LibertyMotionAnimator.h"
#include "LibertyMusesWindow.h"
#include "LibertyMusesNativePanelSmoke.h"
#include "LibertyMusesVoiceSmoke.h"
#include "LibertyMusesRecognitionSmoke.h"
#include "LibertyMusesDialogueSmoke.h"
#include "LibertyMusesHostedPrePostSmoke.h"
#include "LibertyMusesStepGridBridge.h"
bool runLibertyMusesArrangementTransactionSmoke();
bool runLibertyPolyGridProjectRoundTripSmoke();
#include "MidiEditor.h"
#include "PluginHost.h"
#if JUCE_MAC
#include "NativePluginCapture.h"
#endif
// Isolated artwork worker: invoked only in a separate Liberty process.
// Never load third-party plugin code inside the browser for thumbnail generation.
static void renderLibertyPluginArtwork(const juce::String& xmlPath, const juce::File& output)
{
    const auto logFile = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Liberty").getChildFile("PluginArtworkCapture.log");
    logFile.getParentDirectory().createDirectory();
    logFile.replaceWithText("Capture isolee : demarrage\n");
    const auto trace = [logFile](const juce::String& message)
    {
        logFile.appendText(message + "\n");
    };
    const auto fail = [trace](const juce::String& message)
    {
        trace("ECHEC : " + message);
        juce::JUCEApplicationBase::getInstance()->setApplicationReturnValue(7);
        juce::JUCEApplicationBase::getInstance()->quit();
    };

    const auto xml = juce::XmlDocument::parse(juce::File(xmlPath));
    if (xml == nullptr) { fail("Description XML illisible"); return; }
    juce::PluginDescription description;
    if (!description.loadFromXml(*xml)) { fail("Description du plugin invalide"); return; }

    // The editor and its processor must remain alive while the message loop runs.
    struct CaptureState
    {
        std::unique_ptr<juce::AudioPluginInstance> processor;
        std::unique_ptr<juce::AudioProcessorEditor> editor;
        ~CaptureState()
        {
            if (editor != nullptr) editor->removeFromDesktop();
            editor.reset();
            processor.reset();
        }
    };
    auto state = std::make_shared<CaptureState>();
    juce::AudioPluginFormatManager formats;
    formats.addDefaultFormats();
    juce::String error;
    trace("Chargement : " + description.name);
    state->processor = formats.createPluginInstance(description, 44100.0, 512, error);
    if (state->processor == nullptr) { fail("Chargement impossible : " + error); return; }
    if (!state->processor->hasEditor()) { fail("Le plugin ne possede pas d'interface"); return; }
    state->editor.reset(state->processor->createEditorIfNeeded());
    if (state->editor == nullptr) { fail("Creation de l'interface impossible"); return; }
    const auto bounds = state->editor->getLocalBounds();
    if (bounds.getWidth() < 80 || bounds.getHeight() < 60
        || bounds.getWidth() > 4096 || bounds.getHeight() > 4096)
    {
        fail("Dimensions de l'interface invalides");
        return;
    }
    state->editor->addToDesktop(juce::ComponentPeer::windowIsTemporary);
    state->editor->setVisible(true);
    state->editor->toFront(true);
    trace("Interface ouverte. Attente du rendu natif macOS...");

    // Unlike sleeping on the UI thread, this timer lets AU/VST3 native views
    // (including Metal/OpenGL content) process their paint events.
    juce::Timer::callAfterDelay(1800, [state, output, trace, fail]()
    {
       #if JUCE_MAC
        // ScreenCaptureKit runs only inside this disposable artwork worker.
        // A crash or permission failure must never terminate the main DAW.
        juce::Process::makeForegroundProcess();
        state->editor->toFront(true);
        juce::String captureError;
        trace("ScreenCaptureKit : capture dans le processus isole");
        if (!captureLibertyPluginWindowNative(state->processor->getName(), output, captureError))
        {
            // TCC may reject the independently launched helper even though
            // the main Liberty application is authorized. Try JUCE's own
            // editor snapshot, which does not require screen recording.
            // The uniform-image check below prevents saving a white tile.
            trace("Capture macOS indisponible : " + captureError);
            trace("Tentative de capture JUCE sans autorisation TCC.");
            auto snapshot = state->editor->createComponentSnapshot(
                state->editor->getLocalBounds(), false);
            auto stream = output.createOutputStream();
            if (!snapshot.isValid() || stream == nullptr
                || !juce::PNGImageFormat().writeImageToStream(snapshot, *stream))
            {
                fail("Capture native et capture JUCE indisponibles : " + captureError);
                return;
            }
        }
        const auto image = juce::ImageFileFormat::loadFrom(output);
        if (!image.isValid()) { fail("Image macOS invalide"); return; }
        const auto w = image.getWidth(), h = image.getHeight();
        int different = 0, sampled = 0;
        const auto reference = image.getPixelAt(w / 2, h / 2);
        for (int y = h / 10; y < h * 9 / 10; y += juce::jmax(1, h / 24))
            for (int x = w / 10; x < w * 9 / 10; x += juce::jmax(1, w / 32))
            {
                const auto pixel = image.getPixelAt(x, y);
                const int delta = std::abs((int) pixel.getRed() - (int) reference.getRed())
                    + std::abs((int) pixel.getGreen() - (int) reference.getGreen())
                    + std::abs((int) pixel.getBlue() - (int) reference.getBlue());
                if (delta > 36) ++different;
                ++sampled;
            }
        if (sampled == 0 || different < sampled / 50)
        {
            output.deleteFile();
            fail("Image blanche ou uniforme : la fenetre native ne rend pas son contenu dans la capture.");
            return;
        }
        if (output.getSize() > 5 * 1024 * 1024)
        {
            output.deleteFile();
            fail("Capture superieure a 5 Mo");
            return;
        }
        trace("SUCCES : interface native capturee");
        juce::JUCEApplicationBase::getInstance()->setApplicationReturnValue(0);
       #else
        fail("Capture native disponible uniquement sur macOS");
        return;
       #endif
        juce::JUCEApplicationBase::getInstance()->quit();
    });
}
bool handleLibertyArrangementClipKeyPress(const juce::KeyPress& key);
bool handleLibertyMidiNoteSelectionKeyPress(const juce::KeyPress& key); bool handleLibertyMidiQuantizeKeyPress(const juce::KeyPress& key);
void shutdownLibertyMidiKeyboardRouter(); void shutdownLibertyMidiGroupDragInteraction(); void shutdownLibertyAudioRecordingController(); void shutdownLibertyTrackColourInteraction(); void shutdownLibertyMultiMidiClipController(); void shutdownLibertyGridSnapController(); void shutdownLibertyTrackHeaderMixControls(); void shutdownLibertyZoomController(); void shutdownLibertyAudioClipWarpView(); void shutdownLibertyMetronomeController(); void shutdownLibertyBrowserController(); void shutdownLibertyBrowserResizeController(); void shutdownLibertyUILayerCoordinator(); void shutdownLibertyAudioSettingsRelocator(); void shutdownLibertyLanguageController(); void shutdownLibertyToolPaletteController(); void shutdownLibertyAIAdvancedController(); void shutdownLibertyAINoveltyController(); void shutdownLibertyAIArrangerController(); void shutdownLibertyAISongIntelligenceController(); void shutdownLibertyAIComposer2Controller(); void shutdownLibertyAIController(); void shutdownLibertyTrackPluginInsertControls(); void shutdownLibertyPluginDragDropController(); void shutdownLibertyMixConsoleController(); void shutdownLibertyPerformController(); void shutdownLibertyPageModeCoordinator(); void shutdownLibertyUISymbolCleaner(); void shutdownLibertySpliceBrowserController();
static juce::File libertyMotionPreferenceFile()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("Liberty").getChildFile("ui-motion.txt");
}
// PULSE destination and confirmation are explicit. No insertion on menu open,
// dismissal, preview, or generation. Safe pointers cover asynchronous dialogs.
static void requestMusesArrangementInsertion(juce::Component::SafePointer<MainComponent> host,
                                             liberty::muses::Groove groove,juce::Component& anchor)
{
    auto* editor=host.getComponent();
    if(!editor)return;
    const auto notify=[](const juce::String& message){
        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"PULSE",message,"OK");
    };
    if(editor->isAudioPlaying()){notify(juce::String::fromUTF8("Arrêtez la lecture du projet."));return;}
    juce::PopupMenu menu;
    std::vector<std::pair<int,std::shared_ptr<LibertyDrumSampler>>> destinations;
    for(int lane=0;lane<editor->getInstrumentTrackCount();++lane){
        const int logical=editor->getAudioTrackCount()+editor->getMidiTrackCount()+lane;
        auto kit=editor->getMusesKitForLane(lane);
        if(!kit||editor->isFolderTrackLocked(logical))continue;
        destinations.emplace_back(lane,std::move(kit));
        menu.addItem(int(destinations.size()),juce::String(lane+1)+juce::String::fromUTF8(" — ")+editor->getTrackDisplayName(logical));
    }
    if(destinations.empty()){notify(juce::String::fromUTF8("Aucune piste Drum Sampler disponible et déverrouillée."));return;}
    juce::Component::SafePointer<juce::Component> source(&anchor);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&anchor),
        [host,source,groove=std::move(groove),destinations=std::move(destinations),notify](int choice){
            auto* target=host.getComponent();
            if(!target||!source||!source->isShowing()||choice<=0||static_cast<size_t>(choice)>destinations.size())return;
            const auto& destination=destinations[static_cast<size_t>(choice-1)];
            const int lane=destination.first;
            auto kit=target->getMusesKitForLane(lane);
            if(!kit||kit!=destination.second||target->isAudioPlaying()||target->getTimeSignatureNumerator()!=4||target->getTimeSignatureDenominator()!=4){
                notify(juce::String::fromUTF8("Destination modifiée ou signature incompatible (4/4 requis)."));return;
            }
            const double start=target->getMusesSnappedInsertionTime(),bpm=target->getProjectTempoBpm();
            if(start<0.){notify(juce::String::fromUTF8("Position de lecture invalide."));return;}
            const auto plan=liberty::muses::prepareProjectKitGroove(*kit,groove,bpm);
            if(!plan){notify(juce::String::fromUTF8("Affectation MIDI incompatible avec le kit sélectionné."));return;}
            const int logical=target->getAudioTrackCount()+target->getMidiTrackCount()+lane;
            const auto name=target->getTrackDisplayName(logical);
            const auto kitState=kit->createKitXml()->toString();
            LibertyPolyphonicGrid projected;
            const auto* pattern=target->getInstrumentStepSequencer(lane);
            const bool gridReady=pattern&&liberty::muses::projectMusesStepGrid(plan,pattern->polyGrid.stepTicks,projected);
            const auto gridInfo=gridReady
                ?juce::String::fromUTF8("\nSTEP SEQ : import sans perte possible depuis le Piano Roll.")
                :juce::String::fromUTF8("\nSTEP SEQ : grille actuelle incompatible, aucune quantification automatique.");
            const auto message=juce::String::fromUTF8("Insérer cette proposition de 4 mesures dans la piste :\n")+name
                +juce::String::fromUTF8("\nPosition : ")+juce::String(start,3)+" s"
                +juce::String::fromUTF8("\nTempo : ")+juce::String(bpm,2)+" BPM"
                +juce::String::fromUTF8("\nNotes MIDI : ")+juce::String(int(plan.notes.size()))
                +gridInfo+juce::String::fromUTF8("\n\nInsérer et ouvrir le Piano Roll ? Une seule opération d’arrangement, annulable.");
            juce::AlertWindow::showOkCancelBox(juce::AlertWindow::QuestionIcon,juce::String::fromUTF8("PULSE — ARRANGER"),message,
                juce::String::fromUTF8("Insérer + Piano Roll"),"Annuler",source.getComponent(),
                juce::ModalCallbackFunction::create([host,source,groove,kit,kitState,lane,start,bpm,name,notify](int result){
                    auto* current=host.getComponent();
                    if(result!=1||!current||!source||!source->isShowing())return;
                    const int logicalNow=current->getAudioTrackCount()+current->getMidiTrackCount()+lane;
                    if(current->getMusesKitForLane(lane)!=kit||current->getProjectTempoBpm()!=bpm||
                       current->getTrackDisplayName(logicalNow)!=name||kit->createKitXml()->toString()!=kitState){
                        notify(juce::String::fromUTF8("Le projet ou le kit a changé. Relancez l’insertion."));return;
                    }
                    if(!commitLibertyConfirmedMusesGroove(*current,groove,lane,start,true)){
                        notify(juce::String::fromUTF8("Insertion refusée : piste verrouillée, lecture active, chevauchement ou état incompatible."));return;
                    }
                    openLibertyMidiEditorInDock(*current);
                    current->repaint();
                    notify(juce::String::fromUTF8("Clip PULSE inséré dans l’ARRANGER. Piano Roll ouvert. Le pattern STEP SEQ reste inchangé."));
                }));
        });
}
class LibertyMainMenu final : public juce::MenuBarModel
{
public:
    explicit LibertyMainMenu(MainComponent& component) : owner(component)
    {
        const auto file=libertyMotionPreferenceFile();
        if(file.existsAsFile()) LibertyMotion::setAnimationsEnabled(file.loadFileAsString().trim()!="off");
    }
    juce::StringArray getMenuBarNames() override
    {
        return { "Fichier", juce::String::fromUTF8("\xC3\x89" "dition"),
                 juce::String::fromUTF8("Cr\xC3\xA9" "er"), "Lecture",
                 "Affichage", "Naviguer", "IA", "Options", "Aide" };
    }
    juce::PopupMenu getMenuForIndex(int index, const juce::String&) override
    {
        juce::PopupMenu menu;
        switch (index)
        {
            case 0:
                menu.addItem(1001, "Nouveau projet");
                menu.addItem(1002, "Ouvrir un projet...");
                menu.addSeparator();
                menu.addItem(1003, "Enregistrer");
                menu.addItem(1004, "Enregistrer sous...");
                break;
            case 1:
                menu.addItem(2001, "Annuler", false, false);
                menu.addItem(2002, juce::String::fromUTF8("R\xC3\xA9tablir"), false, false);
                break;
            case 2:
                menu.addItem(3001, juce::String::fromUTF8("Cr\xC3\xA9" "er une piste audio"), false, false);
                menu.addItem(3002, juce::String::fromUTF8("Cr\xC3\xA9" "er une piste instrument"), false, false);
                menu.addSeparator();
                menu.addItem(3003, "Dossiers de pistes...");
                break;
            case 3:
                menu.addItem(4001, owner.isAudioPlaying() ? "Pause" : "Lecture");
                menu.addItem(4002, "Stop");
                break;
            case 4:
                menu.addItem(5001, "Mixeur", false, false);
                menu.addItem(5002, juce::String::fromUTF8("S\xC3\xA9quenceur"), false, false);
                break;
            case 5:
                menu.addItem(6001, juce::String::fromUTF8("Aller au début"), false, false);
                break;
            case 6:
                menu.addItem(6501, "Assistant musical IA");
                menu.addItem(6502, "Composition IA");
                menu.addItem(6503, "Arrangement IA");
                menu.addItem(6504, "Analyse musicale IA");
                menu.addSeparator();
                menu.addItem(6510, "LIBERTY MUSES");
                break;
            case 7:
                menu.addItem(7002, "Animations graphiques", true, LibertyMotion::animationsEnabled());
                menu.addSeparator();
                menu.addItem(7001, juce::String::fromUTF8("R\xC3\xA9glages audio et MIDI..."));
                break;
            case 8:
                menu.addItem(8001, juce::String::fromUTF8("\xC3\x80 propos de Liberty"));
                break;
            default: break;
        }
        return menu;
    }
    void menuItemSelected(int commandId, int) override
    {
        if(commandId==6510)
        {
            if(!musesWindow)
            {
                juce::Component::SafePointer<MainComponent> host(&owner);
                musesWindow=std::make_unique<liberty::muses::Window>([host]
                {
                    liberty::muses::TransportSnapshot snapshot;
                    if(auto* editor=host.getComponent())
                    {
                        snapshot.bpm=editor->getProjectTempoBpm();
                        snapshot.ppq=editor->getAudioCurrentTimeSeconds()*snapshot.bpm/60.0;
                        snapshot.playing=editor->isAudioPlaying();
                    }
                    return snapshot;
                },[]{return LibertyMotion::animationsEnabled();},owner.getMusesAudioDeviceManager(),[host]{if(auto* editor=host.getComponent())return editor->getMusesSelectedKit();return std::shared_ptr<LibertyDrumSampler>{};},[host](liberty::muses::Groove groove,juce::Component& anchor){requestMusesArrangementInsertion(host,std::move(groove),anchor);},[host]{if(auto* editor=host.getComponent())return editor->canMusesListen();return false;},[host]{
                    liberty::muses::ProjectFacts facts;auto* editor=host.getComponent();if(!editor)return facts;
                    facts.destinationRevision=editor->getMusesDestinationRevision();
                    facts.available=true;facts.audio=editor->getAudioTrackCount();facts.midi=editor->getMidiTrackCount();facts.instruments=editor->getInstrumentTrackCount();
                    facts.numerator=editor->getTimeSignatureNumerator();facts.denominator=editor->getTimeSignatureDenominator();
                    // Bounded inventory of actual native MIDI lanes, using only
                    // verified plugin descriptions and explicit Drum Sampler assignment.
                    facts.inventoryLimited=facts.midi>16||facts.instruments>16;
                    for(bool instrument:{false,true}){
                        const int count=instrument?facts.instruments:facts.midi;
                        const int selected=instrument?editor->getSelectedPianoInstrumentLane():editor->getMusesSelectedLogicalTrack()-facts.audio;
                        const int first=std::clamp(selected-3,0,std::max(0,count-16));
                        for(int lane=first;lane<std::min(count,first+16);++lane){
                            liberty::muses::ProjectTrackFacts track;track.instrument=instrument;track.lane=lane;
                            track.locked=editor->isFolderTrackLocked(facts.audio+(instrument?facts.midi:0)+lane);
                            if(instrument){
                                if(editor->getMusesKitForLane(lane))track.sound=liberty::muses::ProjectTrackSound::DrumKit;
                                else{juce::PluginDescription description;
                                    if(LibertyPluginHost::instance().getInstrumentDescriptionForTrack(lane,description)&&description.isInstrument)
                                        track.sound=liberty::muses::ProjectTrackSound::Plugin;
                                }
                            }
                            facts.tracks.push_back(track);
                        }
                    }
                    facts.inventoryAvailable=snapshotLibertyMusesProjectTracks(*editor,facts);
                    const int row=editor->getMusesSelectedLogicalTrack();
                    if(row<0||row>=facts.audio+facts.midi+facts.instruments)return facts;
                    if(row<facts.audio){facts.selectedKind=1;facts.selectedNumber=row+1;return facts;}
                    const bool instrument=row>=facts.audio+facts.midi;const int lane=row-facts.audio-(instrument?facts.midi:0);
                    facts.selectedKind=instrument?3:2;facts.selectedNumber=lane+1;
                    std::vector<MidiEngine::NoteEvent> notes;std::int64_t ticks=0;
                    if(snapshotLibertyActiveMusesNotes(*editor,instrument,lane,notes,ticks)){
                        const bool percussion=instrument&&bool(editor->getMusesKitForLane(lane));
                        // Treat MIDI channel 10 as percussion as well; do not infer harmony from mixed percussion.
                        const bool drums=percussion||std::any_of(notes.begin(),notes.end(),[](const auto& n){return n.channel==10;});
                        facts.clip=liberty::muses::analyzeMusesClip(notes,ticks,drums);
                    }
                    return facts;},[host](liberty::muses::Phrase phrase,double bpm,juce::Component& anchor){
                    auto* editor=host.getComponent();if(!editor)return;
                    const auto notify=[](const juce::String& text){juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"ARIA / ATLAS",text,"OK");};
                    if(!editor->canMusesListen()||editor->getProjectTempoBpm()!=bpm||editor->getTimeSignatureNumerator()!=4||editor->getTimeSignatureDenominator()!=4){notify(juce::String::fromUTF8("Le tempo, la signature ou le transport a changé. Rouvrez l’atelier."));return;}
                    const int lane=editor->getSelectedPianoInstrumentLane();
                    if(lane<0||lane>=editor->getInstrumentTrackCount()||editor->getMusesKitForLane(lane)){notify(juce::String::fromUTF8("Sélectionnez une piste instrument mélodique, sans Drum Sampler."));return;}
                    const int logical=editor->getAudioTrackCount()+editor->getMidiTrackCount()+lane;
                    const auto name=editor->getTrackDisplayName(logical);
                    const auto start=editor->getMusesSnappedInsertionTime();
                    juce::Component::SafePointer<juce::Component> source(&anchor);
                    juce::AlertWindow::showOkCancelBox(juce::AlertWindow::QuestionIcon,"ARIA / ATLAS",juce::String::fromUTF8("Insérer 4 mesures dans la piste ")+name+juce::String::fromUTF8(" à ")+juce::String(start,3)+juce::String::fromUTF8(" s ? Opération annulable."),juce::String::fromUTF8("Insérer"),"Annuler",&anchor,
                        juce::ModalCallbackFunction::create([host,source,phrase=std::move(phrase),bpm,lane,name,start,notify](int answer){
                            auto* target=host.getComponent();if(answer!=1||!target||!source||!source->isShowing())return;
                            if(target->getSelectedPianoInstrumentLane()!=lane||target->getProjectTempoBpm()!=bpm||
                               target->getTrackDisplayName(target->getAudioTrackCount()+target->getMidiTrackCount()+lane)!=name||
                               !commitLibertyConfirmedMusesPhrase(*target,phrase,lane,start,true)){
                                notify(juce::String::fromUTF8("Insertion refusée : destination modifiée, verrouillage, chevauchement ou état incompatible."));return;}
                            openLibertyMidiEditorInDock(*target);target->repaint();notify(juce::String::fromUTF8("Proposition insérée. Piano Roll ouvert."));
                        }));
                },[host](std::vector<liberty::muses::Phrase> parts,double bpm,juce::Component& anchor){
                    auto* editor=host.getComponent();if(!editor)return;
                    const auto notify=[](const juce::String& text){juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"MUSES",text,"OK");};
                    const int first=editor->getSelectedPianoInstrumentLane();
                    if(first<0||first>editor->getInstrumentTrackCount()-3||!editor->canMusesListen()||editor->getProjectTempoBpm()!=bpm){
                        notify(juce::String::fromUTF8("Sélectionnez la première de trois pistes instrument existantes, transport arrêté et tempo inchangé."));return;}
                    std::array<juce::String,3> names;
                    const int offset=editor->getAudioTrackCount()+editor->getMidiTrackCount();
                    for(int k=0;k<3;++k){
                        if(editor->getMusesKitForLane(first+k)){notify(juce::String::fromUTF8("Les trois pistes doivent être mélodiques."));return;}
                        names[size_t(k)]=editor->getTrackDisplayName(offset+first+k);
                    }
                    const auto start=editor->getMusesSnappedInsertionTime();
                    juce::Component::SafePointer<juce::Component> source(&anchor);
                    juce::AlertWindow::showOkCancelBox(juce::AlertWindow::QuestionIcon,"MUSES",juce::String::fromUTF8("Insérer les trois parties (4 mesures) à ")+juce::String(start,3)+juce::String::fromUTF8(" s ?\nMélodie : ")+names[0]+"\nAccords : "+names[1]+"\nBasse : "+names[2]+juce::String::fromUTF8("\nUne seule opération annulable."),juce::String::fromUTF8("Insérer"),"Annuler",&anchor,
                        juce::ModalCallbackFunction::create([host,source,parts=std::move(parts),bpm,first,names,start,notify](int answer){
                            auto* target=host.getComponent();if(answer!=1||!target||!source||!source->isShowing())return;
                            if(target->getSelectedPianoInstrumentLane()!=first||target->getProjectTempoBpm()!=bpm||first>target->getInstrumentTrackCount()-3){notify(juce::String::fromUTF8("Destination modifiée."));return;}
                            const int offset=target->getAudioTrackCount()+target->getMidiTrackCount();
                            for(int k=0;k<3;++k)if(target->getTrackDisplayName(offset+first+k)!=names[size_t(k)]){notify(juce::String::fromUTF8("Destination modifiée."));return;}
                            if(!commitLibertyConfirmedMusesEnsemble(*target,parts,first,start,true)){notify(juce::String::fromUTF8("Insertion refusée. Vérifiez les pistes, la signature et les chevauchements."));return;}
                            openLibertyMidiEditorInDock(*target);target->repaint();notify(juce::String::fromUTF8("Trois parties insérées. Une seule annulation restaure le projet."));
                        }));
                },[host](liberty::muses::CustomSong song,liberty::muses::SongMix mix,double bpm,int expectedLane,std::uint64_t expectedRevision,juce::Component& anchor){
                    auto* editor=host.getComponent();if(!editor)return;
                    const auto notify=[](const juce::String& text){juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::InfoIcon,"MUSES",text,"OK");};
                    const int first=editor->getSelectedPianoInstrumentLane();
                    if(expectedLane>=0&&(first!=expectedLane||editor->getMusesDestinationRevision()!=expectedRevision)){
                        notify(juce::String::fromUTF8("Sélectionnez la première piste suggérée. Si le projet a changé, rouvrez l’atelier."));return;
                    }
                    if(first<0||first>editor->getInstrumentTrackCount()-4||!editor->canMusesListen()||editor->getProjectTempoBpm()!=bpm||editor->getTimeSignatureNumerator()!=4||editor->getTimeSignatureDenominator()!=4){
                        notify(juce::String::fromUTF8("Sélectionnez la première de quatre pistes instrument existantes. Transport arrêté, tempo et signature inchangés."));return;}
                    std::array<juce::String,4> names;
                    const int offset=editor->getAudioTrackCount()+editor->getMidiTrackCount();
                    juce::String message=juce::String::fromUTF8("Insérer le morceau (")+juce::String(song.bars)+juce::String::fromUTF8(" mesures) ?\n");
                    constexpr const char* labels[]={"Melodie","Harmonie","Basse","Contrechant"};
                    for(int k=0;k<4;++k){
                        names[size_t(k)]=editor->getTrackDisplayName(offset+first+k);
                        if(mix.enabled[size_t(k)]&&mix.gain[size_t(k)]>0){
                            if(editor->getMusesKitForLane(first+k)){notify(juce::String::fromUTF8("Les pistes actives doivent être mélodiques."));return;}
                            message+=juce::String(k==0?juce::String::fromUTF8("Mélodie"):juce::String(labels[k]))+" : "+names[size_t(k)]+"\n";
                        }
                    }
                    const auto start=editor->getMusesSnappedInsertionTime();
                    const auto revision=editor->getMusesDestinationRevision();
                    const std::array<int,3> inventory{{editor->getAudioTrackCount(),editor->getMidiTrackCount(),editor->getInstrumentTrackCount()}};
                    message+=juce::String::fromUTF8("Position : ")+juce::String(start,3)+juce::String::fromUTF8(" s. Une seule opération annulable.");
                    juce::Component::SafePointer<juce::Component> source(&anchor);
                    juce::AlertWindow::showOkCancelBox(juce::AlertWindow::QuestionIcon,"MUSES",message,juce::String::fromUTF8("Insérer"),"Annuler",&anchor,
                        juce::ModalCallbackFunction::create([host,source,song=std::move(song),mix,bpm,first,names,start,revision,inventory,notify](int answer){
                            auto* target=host.getComponent();if(answer!=1||!target||!source||!source->isShowing())return;
                            if(target->getMusesDestinationRevision()!=revision||inventory!=std::array<int,3>{{target->getAudioTrackCount(),target->getMidiTrackCount(),target->getInstrumentTrackCount()}}||target->getMusesSnappedInsertionTime()!=start||target->getSelectedPianoInstrumentLane()!=first||target->getProjectTempoBpm()!=bpm||first>target->getInstrumentTrackCount()-4){notify(juce::String::fromUTF8("Destination modifiée."));return;}
                            const int offset=target->getAudioTrackCount()+target->getMidiTrackCount();
                            for(int k=0;k<4;++k)if(target->getTrackDisplayName(offset+first+k)!=names[size_t(k)]){notify(juce::String::fromUTF8("Destination modifiée."));return;}
                            if(!commitLibertyConfirmedMusesSong(*target,song,mix,first,start,true)){notify(juce::String::fromUTF8("Insertion refusée : piste verrouillée, collision ou état incompatible."));return;}
                            target->repaint();notify(juce::String::fromUTF8("Morceau inséré. Une seule annulation restaure le projet."));
                        }));
                },[host]{
                    liberty::muses::AudioSources sources;auto* editor=host.getComponent();
                    if(!editor||!editor->canMusesListen())return sources;
                    const int count=editor->getAudioTrackCount();
                    const int first=std::clamp(editor->getMusesSelectedLogicalTrack()-3,0,std::max(0,count-8));
                    for(int lane=first;lane<std::min(count,first+8);++lane){
                        const auto snapshot=editor->getMusesAudioTrackSnapshot(lane);
                        auto clips=editor->getMusesTimelineClips(lane);
                        const auto start=editor->getAudioCurrentTimeSeconds();
                        bool limited=clips.size()>32;
                        if(limited)clips.clear();
                        if((snapshot.loaded&&snapshot.valid&&snapshot.buffer)||!clips.empty())
                            sources.push_back({lane,snapshot.sampleRate,snapshot.buffer,std::move(clips),start,limited});
                    }
                    return sources;
                },liberty::muses::PrePostControls{
                    [host]{if(auto* editor=host.getComponent())return editor->getAudioTrackCount();return 0;},
                    [host](int lane){if(auto* editor=host.getComponent())return editor->armMusesPrePost(lane);return false;},
                    [host](liberty::muses::PrePostSnapshot& result){if(auto* editor=host.getComponent())return editor->takeMusesPrePost(result);return false;},
                    [host]{if(auto* editor=host.getComponent())editor->cancelMusesPrePost();},
                    [host]()->std::optional<std::uint64_t>{if(auto* editor=host.getComponent())return editor->getMusesDestinationRevision();return std::nullopt;},
             [host](const liberty::muses::PrePostSnapshot* pcm,size_t delay,bool match,bool post){
                 if(auto* editor=host.getComponent())return editor->monitorMusesCapture(1,pcm,delay,match,post);
                 return false;
             },
             [host](int lane)->std::function<bool(double)>{
                 if(auto* editor=host.getComponent())return editor->bindMusesFader(lane);
                 return {};
             },
             [host](bool redo){
                 if(auto* editor=host.getComponent())return editor->musesHistoryLane(redo);
                 return -1;
             },
             [host](bool redo,int lane){
                 if(auto* editor=host.getComponent())return editor->restoreMusesFader(redo,lane);
                 return false;
             }
                });
            }
            musesWindow->setVisible(true);
            musesWindow->toFront(true);
            return;
        }
        if(commandId==7002)
        {
            const bool next=!LibertyMotion::animationsEnabled();
            const auto file=libertyMotionPreferenceFile();
            if(!file.getParentDirectory().createDirectory().wasOk() || !file.replaceWithText(next?"on":"off"))
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"Liberty",
                    juce::String::fromUTF8("Impossible de mémoriser la préférence d'animation."),"OK");
                return;
            }
            LibertyMotion::setAnimationsEnabled(next);
            owner.getTopLevelComponent()->repaint();
            menuItemsChanged();
            return;
        }
        owner.performMainMenuAction(commandId);
    }
private:
    MainComponent& owner;
    std::unique_ptr<liberty::muses::Window> musesWindow;
};
// Liberty Obsidian: a scoped, reusable menu skin based on the welcome screen.
class LibertyMenuLookAndFeel final : public LibertyUI::ObsidianMenuStyle
{
    LibertyMotion::Animator hoverMotion{"libertyMotionHover"};
public:
    LibertyMenuLookAndFeel()
    {
        setColour(juce::TooltipWindow::backgroundColourId, LibertyUI::Colour::panel);
        setColour(juce::TooltipWindow::textColourId, LibertyUI::Colour::textPrimary);
        setColour(juce::TooltipWindow::outlineColourId, LibertyUI::Colour::accentBlue);
        setColour(juce::PopupMenu::backgroundColourId, LibertyUI::Colour::panel);
        setColour(juce::PopupMenu::textColourId, LibertyUI::Colour::textPrimary);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, LibertyUI::Colour::selection);
        setColour(juce::PopupMenu::highlightedTextColourId, LibertyUI::Colour::accentLight);
        setColour(juce::TextButton::buttonColourId, LibertyUI::Colour::control);
        setColour(juce::TextButton::buttonOnColourId, LibertyUI::Colour::active);
        setColour(juce::TextButton::textColourOffId, LibertyUI::Colour::textPrimary);
        setColour(juce::TextButton::textColourOnId, LibertyUI::Colour::accentLight);
        setColour(juce::Slider::trackColourId, LibertyUI::Colour::dividerSoft);
        setColour(juce::Slider::thumbColourId, LibertyUI::Colour::accentLight);
        // Shared Obsidian palette for all ComboBoxes and their popup lists.
        setColour(juce::ComboBox::backgroundColourId, LibertyUI::Colour::control);
        setColour(juce::ComboBox::textColourId, LibertyUI::Colour::textPrimary);
        setColour(juce::ComboBox::outlineColourId, LibertyUI::Colour::divider);
        setColour(juce::ComboBox::arrowColourId, LibertyUI::Colour::accent);
        setColour(juce::ComboBox::focusedOutlineColourId, LibertyUI::Colour::accent);
        setColour(juce::TextEditor::backgroundColourId, LibertyUI::Colour::panel);
        setColour(juce::TextEditor::textColourId, LibertyUI::Colour::textPrimary);
        setColour(juce::TextEditor::outlineColourId, LibertyUI::Colour::divider);
        setColour(juce::TextEditor::focusedOutlineColourId, LibertyUI::Colour::accent);
        setColour(juce::AlertWindow::backgroundColourId, juce::Colour(0xff112431));
        setColour(juce::AlertWindow::textColourId, juce::Colour(0xffe8f3fa));
        setColour(juce::AlertWindow::outlineColourId, juce::Colour(0xff41677a));
    }

    // One visual vocabulary for actual interactive JUCE controls throughout
    // ARRANGEMENT, PERFORMANCE and the dock. Layout and callbacks are untouched.
    void drawButtonBackground(juce::Graphics& g,juce::Button& button,
                              const juce::Colour&,bool hover,bool pressed) override
    {
        auto* textButton=dynamic_cast<juce::TextButton*>(&button);
        if(textButton==nullptr)
        {
            juce::LookAndFeel_V4::drawButtonBackground(g,button,
                button.findColour(juce::TextButton::buttonColourId),hover,pressed);
            return;
        }
        const auto r=button.getLocalBounds().toFloat().reduced(0.8f);
        if(r.getWidth()<3.f||r.getHeight()<3.f)return;
        const bool active=button.getToggleState();
        auto base=button.findColour(active?
            juce::TextButton::buttonOnColourId:
            juce::TextButton::buttonColourId);
        const float motion=hoverMotion.request(button,
            !button.isEnabled()?0.f:pressed?1.f:hover?0.65f:0.f);
        base=base.brighter(motion*0.22f);
        if(!button.isEnabled())base=base.withMultipliedAlpha(0.45f);
        const float radius=juce::jmin(8.f,r.getHeight()*0.24f);
        g.setGradientFill(juce::ColourGradient(
            base.brighter(0.13f),r.getX(),r.getY(),
            base.darker(0.19f),r.getRight(),r.getBottom(),false));
        g.fillRoundedRectangle(r,radius);
        const auto stroke=active?LibertyUI::Colour::accent:
            LibertyUI::Colour::divider.interpolatedWith(
                LibertyUI::Colour::accentBlue,motion);
        g.setColour(stroke.withAlpha(button.isEnabled()?
            (active?0.96f:0.60f+motion*0.25f):0.25f));
        g.drawRoundedRectangle(r.reduced(0.4f),radius,active?1.35f:0.8f);
        if(button.hasKeyboardFocus(true))
        {
            g.setColour(LibertyUI::Colour::accentLight);
            g.drawRoundedRectangle(r.reduced(1.8f),radius,1.1f);
        }
        if(active && r.getWidth()>12.f)
            LibertyUI::accentRule(g,juce::Rectangle<float>(
                r.getX()+5.f,r.getBottom()-2.4f,r.getWidth()-10.f,1.7f));
    }

    void drawButtonText(juce::Graphics& g,juce::TextButton& b,
                        bool hover,bool) override
    {
        const bool active=b.getToggleState();
        auto colour=b.findColour(active?
            juce::TextButton::textColourOnId:
            juce::TextButton::textColourOffId);
        if(hover && b.isEnabled())colour=colour.brighter(0.13f);
        g.setColour(colour.withMultipliedAlpha(b.isEnabled()?1.f:0.48f));
        const auto height=b.getHeight();
        g.setFont(juce::Font(juce::jlimit(9.f,12.f,
            (float)height*0.37f),juce::Font::bold));
        g.drawFittedText(b.getButtonText(),b.getLocalBounds().reduced(5,2),
            juce::Justification::centred,1,0.80f);
    }

    void drawLinearSlider(juce::Graphics& g,int x,int y,int width,int height,
                          float sliderPos,float minPos,float maxPos,
                          const juce::Slider::SliderStyle style,
                          juce::Slider& slider) override
    {
        if(style!=juce::Slider::LinearHorizontal || width<20 || height<12)
        {
            juce::LookAndFeel_V4::drawLinearSlider(g,x,y,width,height,
                sliderPos,minPos,maxPos,style,slider);
            return;
        }
        const float cy=(float)y+height*0.50f;
        const float left=(float)x+5.f;
        const float right=(float)(x+width)-5.f;
        const float thumb=juce::jlimit(left,right,sliderPos);
        const auto rail=juce::Rectangle<float>(left,cy-2.3f,right-left,4.6f);
        g.setColour(LibertyUI::Colour::canvasDeep);
        g.fillRoundedRectangle(rail,2.3f);
        g.setColour(LibertyUI::Colour::divider.withAlpha(0.75f));
        g.drawRoundedRectangle(rail,2.3f,0.75f);
        if(thumb>left)
        {
            g.setGradientFill(juce::ColourGradient(
                LibertyUI::Colour::accentBlue.withAlpha(0.86f),left,cy,
                LibertyUI::Colour::accent.withAlpha(0.98f),thumb,cy,false));
            g.fillRoundedRectangle(juce::Rectangle<float>(
                left,cy-2.3f,thumb-left,4.6f),2.3f);
        }
        const float focus=hoverMotion.request(slider,
            slider.isEnabled()&&slider.isMouseOverOrDragging()?1.f:0.f);
        g.setColour(LibertyUI::Colour::accent.withAlpha(0.12f+focus*0.23f));
        g.fillEllipse(thumb-7.7f,cy-7.7f,15.4f,15.4f);
        g.setColour(slider.isEnabled()?LibertyUI::Colour::accentLight:
                    LibertyUI::Colour::textMuted);
        g.fillEllipse(thumb-4.9f,cy-4.9f,9.8f,9.8f);
        g.setColour(LibertyUI::Colour::canvasDeep.withAlpha(0.7f));
        g.drawEllipse(thumb-4.9f,cy-4.9f,9.8f,9.8f,0.7f);
    }

    void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float position,float start,float end,juce::Slider& slider) override
    {
        LibertyPrecision::drawDial(g,x,y,w,h,position,start,end,slider);
    }

    void drawPopupMenuItem(juce::Graphics& g,const juce::Rectangle<int>& area,
        bool separator,bool active,bool highlighted,bool ticked,bool submenu,
        const juce::String& text,const juce::String& shortcut,const juce::Drawable* icon,
        const juce::Colour* textColour) override
    {
        LibertyUI::ObsidianMenuStyle::drawPopupMenuItem(g,area,separator,active,highlighted,ticked,submenu,text,shortcut,icon,textColour);
    }

    // Obsidian controls: rounded surfaces, clear focus and generous hit targets.
    void drawComboBox(juce::Graphics& g, int width, int height, bool,
                      int, int, int, int, juce::ComboBox& box) override
    {
        const auto bounds = juce::Rectangle<float>(0.5f, 0.5f,
                                                    (float)width - 1.0f, (float)height - 1.0f);
        const float motion=hoverMotion.request(box,
            box.isEnabled()&&box.isMouseOverOrDragging()?1.f:0.f);
        g.setColour(box.findColour(juce::ComboBox::backgroundColourId)
            .interpolatedWith(LibertyUI::Colour::surfaceRaised,motion*0.45f));
        g.fillRoundedRectangle(bounds, 7.0f);
        g.setColour(box.findColour(box.hasKeyboardFocus(true)
                                  ? juce::ComboBox::focusedOutlineColourId
                                  : juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle(bounds, 7.0f, box.hasKeyboardFocus(true) ? 1.6f : 1.0f);
        const float cx = (float)width - 15.0f;
        const float cy = (float)height * 0.5f;
        juce::Path chevron;
        chevron.startNewSubPath(cx - 4.0f, cy - 2.0f);
        chevron.lineTo(cx, cy + 2.0f);
        chevron.lineTo(cx + 4.0f, cy - 2.0f);
        g.setColour(box.findColour(juce::ComboBox::arrowColourId)
                       .withAlpha(box.isEnabled() ? 1.0f : 0.35f));
        g.strokePath(chevron, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved,
                                                   juce::PathStrokeType::rounded));
    }

    juce::Label* createComboBoxTextBox(juce::ComboBox& box) override
    {
        auto* label = juce::LookAndFeel_V4::createComboBoxTextBox(box);
        label->setJustificationType(juce::Justification::centredLeft);
        return label;
    }

    void drawMenuBarBackground(juce::Graphics& g, int width, int height,
                               bool, juce::MenuBarComponent&) override
    {
        g.setGradientFill(juce::ColourGradient(
            LibertyUI::Colour::header,0.f,0.f,
            LibertyUI::Colour::canvas,0.f,(float)height,false));
        g.fillRect(0,0,width,height);
        g.setColour(LibertyUI::Colour::dividerSoft);
        g.fillRect(0,height-1,width,1);
    }

    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override
    {
        LibertyUI::ObsidianMenuStyle::drawPopupMenuBackground(g,width,height);
    }
};
// Test-only CLI: exercise Liberty's real audio engine without opening the UI.
static bool renderRicheFixture(const juce::StringArray& args)
{
    if (args.size() != 5) return false;
    const juce::File input(args[1]), output(args[2]);
    const double ratio = args[3].getDoubleValue();
    const int block = args[4].getIntValue();
    if (!input.existsAsFile() || ratio <= 0.0 || ratio > 8.0 || block < 16 || block > 8192)
        return false;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(input));
    if (!reader || reader->sampleRate <= 0.0 || reader->lengthInSamples <= 0)
        return false;
    const double rate = reader->sampleRate;
    const double originalSeconds = (double) reader->lengthInSamples / rate;
    const double targetSeconds = originalSeconds * ratio;
    const auto count64 = (std::int64_t) std::llround(targetSeconds * rate);
    if (count64 <= 0 || count64 > 48000 * 600) return false;
    AudioEngine engine;
    juce::AudioBuffer<float> empty(2, 0);
    if (!engine.renderOfflineForTesting(empty, rate, block)) return false;
    juce::String error;
    if (!engine.loadAudioFileIntoTrack(0, input, error)) return false;
    if (!engine.restoreTrackWarpState(0, true, 4,
            { { 0.0, 0.0 }, { originalSeconds, targetSeconds } })) return false;
    juce::AudioBuffer<float> rendered(2, (int) count64);
    if (!engine.renderOfflineForTesting(rendered, rate, block)) return false;
    output.getParentDirectory().createDirectory();
    std::unique_ptr<juce::FileOutputStream> stream(output.createOutputStream());
    if (!stream) return false;
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer(wav.createWriterFor(stream.get(),
        rate, 2, 24, {}, 0));
    if (!writer) return false;
    stream.release();
    return writer->writeFromAudioSampleBuffer(rendered, 0, rendered.getNumSamples());
}
// Test-only stress path: the spectral worker renders a real imported WAV
// while the UI-equivalent thread repeatedly changes track ownership.
// No hardware callback, third-party plugin or saved project is involved.
static bool runSpectralTrackLifetimeSmoke(const juce::StringArray& args)
{
    if (args.size() != 2) return false;
    const juce::File source(args[1]);
    if (!source.existsAsFile()) return false;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(source));
    if (!reader || reader->sampleRate <= 0.0 || reader->lengthInSamples < 4096)
        return false;
    const double seconds = static_cast<double>(reader->lengthInSamples) / reader->sampleRate;
    AudioEngine engine;
    juce::AudioBuffer<float> empty(2, 0);
    if (!engine.renderOfflineForTesting(empty, reader->sampleRate, 64))
        return false;
    // Four persistent spectral tracks make the worker process multiple
    // independent caches while the fifth track is repeatedly inserted/removed.
    juce::String error;
    for (int track = 0; track < 4; ++track)
    {
        if (!engine.loadAudioFileIntoTrack(track, source, error))
            return false;
        if (!engine.restoreTrackWarpState(track, true, 2,
            { { 0.0, 0.0 }, { seconds, seconds * 1.5 } }))
            return false;
    }
    // Reject a false pass if any of the four spectral workers' track
    // generations failed to produce a ready cache.
    bool cacheWasPublished = false;
    for (int wait = 0; wait < 500; ++wait)
    {
        cacheWasPublished = true;
        for (int track = 0; track < 4; ++track)
            cacheWasPublished = engine.isSpectralCacheReadyForTesting(track)
                && cacheWasPublished;
        if (cacheWasPublished) break;
        juce::Thread::sleep(10);
    }
    if (!cacheWasPublished)
    {
        std::fprintf(stderr, "SPECTRAL_TRACK_ERROR cache_not_published\n");
        return false;
    }
    // Regression: restoring a different warp mode must invalidate the
    // previously published spectral cache. Mode 4 cannot regenerate FFT.
    if (!engine.restoreTrackWarpState(0, true, 4,
        { { 0.0, 0.0 }, { seconds, seconds * 1.5 } }))
        return false;
    if (engine.isSpectralCacheReadyForTesting(0))
    {
        std::fprintf(stderr, "SPECTRAL_TRACK_ERROR stale_cache_after_restore\n");
        return false;
    }
    if (!engine.restoreTrackWarpState(0, true, 2,
        { { 0.0, 0.0 }, { seconds, seconds * 1.5 } }))
        return false;
    bool restoredCacheReady = false;
    for (int wait = 0; wait < 500; ++wait)
    {
        if (engine.isSpectralCacheReadyForTesting(0))
        {
            restoredCacheReady = true;
            break;
        }
        juce::Thread::sleep(10);
    }
    if (!restoredCacheReady)
    {
        std::fprintf(stderr, "SPECTRAL_TRACK_ERROR cache_not_rebuilt_after_restore\n");
        return false;
    }
    const auto fftStartsBefore = engine.getSpectralFftStartsForTesting();
    // Repeated formant changes invalidate the FFT cache during track edits.
    // This makes the measurement exercise cache regeneration, not just an
    // already warmed-up idle worker.
    std::vector<double> addLockAcquisitionMs, removeLockAcquisitionMs;
    addLockAcquisitionMs.reserve(120);
    removeLockAcquisitionMs.reserve(120);
    std::vector<double> addDurationsMs, removeDurationsMs;
    addDurationsMs.reserve(120);
    removeDurationsMs.reserve(120);
    using TestClock = std::chrono::steady_clock;
    for (int iteration = 0; iteration < 120; ++iteration)
    {
        if ((iteration % 12) == 0)
            for (int track = 0; track < 4; ++track)
                engine.setTrackWarpFormant(track, ((iteration / 12 + track) % 2) == 0 ? 1.5 : -1.5);
        const auto addStart = TestClock::now();
        const int newTrack = engine.addAudioTrack();
        const auto addEnd = TestClock::now();
        if (newTrack < 0) return false;
        const bool removed = engine.removeAudioTrack(newTrack);
        const auto removeEnd = TestClock::now();
        if (!removed) return false;
        addLockAcquisitionMs.push_back(
            engine.getLastSpectralAddLockAcquisitionNsForTesting() / 1000000.0);
        removeLockAcquisitionMs.push_back(
            engine.getLastSpectralRemoveLockAcquisitionNsForTesting() / 1000000.0);
        addDurationsMs.push_back(
            std::chrono::duration<double, std::milli>(addEnd - addStart).count());
        removeDurationsMs.push_back(
            std::chrono::duration<double, std::milli>(removeEnd - addEnd).count());
        if ((iteration % 8) == 0)
            juce::Thread::sleep(2);
    }
    bool cacheRecovered = false;
    for (int wait = 0; wait < 500; ++wait)
    {
        cacheRecovered = true;
        for (int track = 0; track < 4; ++track)
            cacheRecovered = engine.isSpectralCacheReadyForTesting(track)
                && cacheRecovered;
        if (cacheRecovered) break;
        juce::Thread::sleep(10);
    }
    // Confirm the cache is not just marked ready: the real headless callback
    // must still render finite, audible audio from all four spectral tracks.
    juce::AudioBuffer<float> postEditAudio(2, 16384);
    postEditAudio.clear();
    if (!engine.renderOfflineForTesting(postEditAudio, reader->sampleRate, 64, true))
    {
        std::fprintf(stderr, "SPECTRAL_TRACK_ERROR post_edit_render_failed\n");
        return false;
    }
    double renderedEnergy = 0.0;
    for (int channel = 0; channel < postEditAudio.getNumChannels(); ++channel)
    {
        const float* samples = postEditAudio.getReadPointer(channel);
        for (int sample = 0; sample < postEditAudio.getNumSamples(); ++sample)
        {
            const double value = samples[sample];
            if (!std::isfinite(value))
            {
                std::fprintf(stderr, "SPECTRAL_TRACK_ERROR non_finite_post_edit_audio\n");
                return false;
            }
            renderedEnergy += value * value;
        }
    }
    if (renderedEnergy < 1.0e-9)
    {
        std::fprintf(stderr, "SPECTRAL_TRACK_ERROR silent_post_edit_audio\n");
        return false;
    }
    const auto fftStartsAfter = engine.getSpectralFftStartsForTesting();
    if (!cacheRecovered || fftStartsAfter <= fftStartsBefore)
    {
        std::fprintf(stderr,
            "SPECTRAL_TRACK_ERROR fft_not_regenerated starts_before=%llu starts_after=%llu recovered=%d\n",
            static_cast<unsigned long long>(fftStartsBefore),
            static_cast<unsigned long long>(fftStartsAfter),
            cacheRecovered ? 1 : 0);
        return false;
    }
    const auto summarise = [](std::vector<double> values)
    {
        std::sort(values.begin(), values.end());
        const auto p95Index = static_cast<std::size_t>(0.95 * (values.size() - 1));
        return std::pair<double, double> { values[p95Index], values.back() };
    };
    const auto addStats = summarise(addDurationsMs);
    const auto removeStats = summarise(removeDurationsMs);
    const auto addLockStats = summarise(addLockAcquisitionMs);
    const auto removeLockStats = summarise(removeLockAcquisitionMs);
    // Stable machine-readable output for CI. Measure only; latency limits
    // will be calibrated from multiple runners rather than guessed.
    std::printf("SPECTRAL_TRACK_LATENCY add_p95_ms=%.3f add_max_ms=%.3f "
                "remove_p95_ms=%.3f remove_max_ms=%.3f operations=120 fft_starts=%llu "
                "add_lock_max_ms=%.3f remove_lock_max_ms=%.3f\n",
                addStats.first, addStats.second, removeStats.first, removeStats.second,
                static_cast<unsigned long long>(fftStartsAfter - fftStartsBefore),
                addLockStats.second, removeLockStats.second);
    std::fflush(stdout);
    return true;
}
#include "../Tests/AudioClipPlaybackSmoke.h"
#include "../Tests/LibertyCpuPerformanceSmoke.h"
#include "LibertyPhysicalQualificationRunner.h"
#include "../Tests/ChannelProcessingSmoke.h"
void shutdownLibertyTestControllers(){LibertyDeferredUi::stopEarly();shutdownLibertySpliceBrowserController();shutdownLibertyToolPaletteController();shutdownLibertyLanguageController();shutdownLibertyAudioSettingsRelocator();shutdownLibertyAIComposer2Controller();shutdownLibertyAISongIntelligenceController();shutdownLibertyAIArrangerController();shutdownLibertyAINoveltyController();shutdownLibertyAIAdvancedController();shutdownLibertyAIController();shutdownLibertyUILayerCoordinator();shutdownLibertyBrowserResizeController();shutdownLibertyUISymbolCleaner();shutdownLibertyPageModeCoordinator();shutdownLibertyPluginDragDropController();shutdownLibertyBrowserController();shutdownLibertyPerformController();shutdownLibertyMixConsoleController();shutdownLibertyTrackPluginInsertControls();shutdownLibertyMetronomeController();shutdownLibertyAudioClipWarpView();shutdownLibertyZoomController();shutdownLibertyTrackHeaderMixControls();shutdownLibertyGridSnapController();shutdownLibertyMultiMidiClipController();shutdownLibertyTrackColourInteraction();shutdownLibertyAudioRecordingController();shutdownLibertyMidiKeyboardRouter();shutdownLibertyMidiGroupDragInteraction();shutdownLibertyMidiNoteSelectionInteraction();shutdownLibertyMidiEditor();}
bool runLibertyArrangementToolsSmoke();
class LibertyApplication final:public juce::JUCEApplication{public:const juce::String getApplicationName()override{return"Liberty";}const juce::String getApplicationVersion()override{return"0.1.0";}bool moreThanOneInstanceAllowed()override{return true;}void initialise(const juce::String&cmd)override{juce::StringArray a;a.addTokens(cmd,true);a.removeEmptyStrings();if(a.size()>0&&a[0]=="--physical-audio-devices"){setApplicationReturnValue(LibertyPhysical::listDevices(juce::JUCEApplicationBase::getCommandLineParameterArray())?0:17);quit();return;}if(a.size()>0&&a[0]=="--physical-audio-qualification"){physicalQualification=std::make_unique<LibertyPhysical::Runner>();physicalQualification->start(juce::JUCEApplicationBase::getCommandLineParameterArray());return;}LibertyDeferredUi::startAll();if(a.size()>0&&a[0]=="--muses-hosted-prepost-test"){const bool ok=liberty::muses::runHostedPrePostSmoke(a);setApplicationReturnValue(ok?0:16);quit();return;}if(a.size()>0&&a[0]=="--muses-dialogue-test"){const bool ok=liberty::muses::runDialogueSmoke();setApplicationReturnValue(ok?0:15);quit();return;}if(a.size()>0&&a[0]=="--muses-recognition-test"){const bool ok=liberty::muses::runRecognitionSmoke();setApplicationReturnValue(ok?0:14);quit();return;}if(a.size()>0&&a[0]=="--muses-voice-test"){const bool ok=liberty::muses::runVoiceEngineSmoke();setApplicationReturnValue(ok?0:13);quit();return;}if(a.size()>0&&a[0]=="--muses-arranger-transaction-test"){const bool ok=runLibertyMusesArrangementTransactionSmoke();setApplicationReturnValue(ok?0:12);quit();return;}if(a.size()>0&&a[0]=="--muses-native-panel-test"){const bool ok=liberty::muses::runNativePanelSmoke();setApplicationReturnValue(ok?0:11);quit();return;}if(a.size()>0&&a[0]=="--step-sequencer-phase5-test"){const bool ok=runLibertyPolyGridProjectRoundTripSmoke();setApplicationReturnValue(ok?0:9);quit();return;}if(a.size()>0&&a[0]=="--channel-processing-test"){const bool ok=runLibertyChannelProcessingSmoke();setApplicationReturnValue(ok?0:6);quit();return;}if(a.size()>0&&a[0]=="--arrangement-tools-test"){const bool ok=runLibertyArrangementToolsSmoke();setApplicationReturnValue(ok?0:5);quit();return;}if(a.size()>0&&a[0]=="--cpu-performance-test"){const bool ok=runLibertyCpuPerformanceSmoke();setApplicationReturnValue(ok?0:10);quit();return;}if(a.size()>0&&a[0]=="--audio-clip-playback-test"){const bool ok=runLibertyAudioClipPlaybackSmoke();setApplicationReturnValue(ok?0:4);quit();return;}if(a.size()>0&&a[0]=="--render-riche-test"){const bool ok=renderRicheFixture(a);setApplicationReturnValue(ok?0:3);quit();return;}if(a.size()>0&&a[0]=="--spectral-track-lifetime-test"){const bool ok=runSpectralTrackLifetimeSmoke(a);setApplicationReturnValue(ok?0:8);quit();return;}if(a.size()>=3&&a[0]=="--liberty-artwork-worker"){renderLibertyPluginArtwork(a[1],juce::File(a[2]));return;}if(a.size()>=3&&a[0]=="--liberty-scan-vst3"){bool ok=LibertyPluginHost::runSingleVST3ScanHelper(a[1],juce::File(a[2]));setApplicationReturnValue(ok?0:2);quit();return;}applicationMenuLookAndFeel=std::make_unique<LibertyMenuLookAndFeel>();juce::LookAndFeel::setDefaultLookAndFeel(applicationMenuLookAndFeel.get());mainWindow=std::make_unique<MainWindow>(getApplicationName());}void shutdown()override{physicalQualification.reset();if(mainWindow){LibertyDeferredUi::stopEarly();shutdownLibertySpliceBrowserController();shutdownLibertyToolPaletteController();shutdownLibertyLanguageController();shutdownLibertyAudioSettingsRelocator();shutdownLibertyAIComposer2Controller();shutdownLibertyAISongIntelligenceController();shutdownLibertyAIArrangerController();shutdownLibertyAINoveltyController();shutdownLibertyAIAdvancedController();shutdownLibertyAIController();shutdownLibertyUILayerCoordinator();shutdownLibertyBrowserResizeController();shutdownLibertyUISymbolCleaner();shutdownLibertyPageModeCoordinator();shutdownLibertyPluginDragDropController();shutdownLibertyBrowserController();shutdownLibertyPerformController();shutdownLibertyMixConsoleController();shutdownLibertyTrackPluginInsertControls();shutdownLibertyMetronomeController();shutdownLibertyAudioClipWarpView();shutdownLibertyZoomController();shutdownLibertyTrackHeaderMixControls();shutdownLibertyGridSnapController();shutdownLibertyMultiMidiClipController();shutdownLibertyTrackColourInteraction();shutdownLibertyAudioRecordingController();shutdownLibertyMidiKeyboardRouter();shutdownLibertyMidiGroupDragInteraction();shutdownLibertyMidiNoteSelectionInteraction();shutdownLibertyMidiEditor();mainWindow.reset();juce::LookAndFeel::setDefaultLookAndFeel(nullptr);applicationMenuLookAndFeel.reset();LibertyPluginHost::instance().shutdown();LibertyDeferredUi::stopAll();std::_Exit(0);}LibertyDeferredUi::stopAll();}void systemRequestedQuit()override{if(mainWindow)mainWindow->requestClose();else quit();}void anotherInstanceStarted(const juce::String&)override{}private:
std::unique_ptr<LibertyPhysical::Runner> physicalQualification;
std::unique_ptr<LibertyMenuLookAndFeel> applicationMenuLookAndFeel;
// First-run project chooser: custom-painted, scalable and blocking the editor
// until the user explicitly chooses a session template.
class LibertyWelcomeScreen final : public juce::Component
{
public:
    explicit LibertyWelcomeScreen(std::function<void(int,int)> chosen, std::function<void(const juce::File&)> openRecent)
        : onChoose(std::move(chosen)), onOpenRecent(std::move(openRecent))
    {
        setInterceptsMouseClicks(true, true);
        setWantsKeyboardFocus(true);
        recentProjectsButton.setButtonText(juce::String::fromUTF8("Projets récents  ▾"));
        recentProjectsButton.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff244653));
        recentProjectsButton.setColour(juce::TextButton::textColourOffId, juce::Colour(0xffeffbff));
        recentProjectsButton.onClick = [this]
        {
            juce::PopupMenu menu;
            auto listFile = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                .getChildFile("Liberty").getChildFile("recent-projects.txt");
            juce::StringArray paths;
            if (listFile.existsAsFile())
                for (const auto& line : juce::StringArray::fromLines(listFile.loadFileAsString()))
                {
                    const auto path = line.trim();
                    if (path.isNotEmpty() && juce::File(path).existsAsFile()
                        && juce::File(path).hasFileExtension("bsmproj") && !paths.contains(path))
                        paths.add(path);
                    if (paths.size() >= 10) break;
                }
            if (paths.isEmpty())
                menu.addItem(1, juce::String::fromUTF8("Aucun projet récent"), false, false);
            else
                for (int i = 0; i < paths.size(); ++i)
                {
                    const auto file = juce::File(paths[i]);
                    menu.addItem(i + 1, file.getFileNameWithoutExtension());
                }
            menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&recentProjectsButton),
                [this, paths](int choice)
                {
                    if (choice > 0 && choice <= paths.size() && onOpenRecent)
                        onOpenRecent(juce::File(paths[choice - 1]));
                });
        };
        addAndMakeVisible(recentProjectsButton);
        const juce::String names[] = { "SESSION VIDE", "2 PISTES AUDIO", "2 INSTRUMENTS", "2 AUDIO + 2 INSTRUMENTS", "8 AUDIO + 8 INSTRUMENTS" };
        const juce::String descriptions[] = {
            "Une session vierge. Construisez votre projet librement.",
            juce::String::fromUTF8("Deux pistes audio prêtes pour enregistrer et mixer."),
            juce::String::fromUTF8("Deux pistes d'instruments virtuels et leurs éditeurs."),
            "Deux pistes audio et deux instruments virtuels.",
            "Huit pistes audio et huit instruments virtuels."
        };
        for (int i = 0; i < 5; ++i)
        {
            auto button = std::make_unique<juce::TextButton>();
            button->setButtonText(names[i]);
            button->setTooltip(descriptions[i]);
            button->setMouseClickGrabsKeyboardFocus(false);
            button->setColour(juce::TextButton::buttonColourId, juce::Colour(0xff244653));
            button->setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff347483));
            button->setColour(juce::TextButton::textColourOffId, juce::Colour(0xffeffbff));
            button->onClick = [this,i] { if (onChoose) onChoose(i == 1 || i == 3 ? 2 : i == 4 ? 8 : 0, i == 2 || i == 3 ? 2 : i == 4 ? 8 : 0); };
            addAndMakeVisible(*button);
            buttons.push_back(std::move(button));
        }
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff09121c));
        const auto w = (float)getWidth(), h = (float)getHeight();
        juce::ColourGradient glow(juce::Colour(0xff183f50), w * .5f, h * .24f,
                                  juce::Colour(0xff09121c), w * .5f, h * .85f, true);
        g.setGradientFill(glow);
        g.fillRect(getLocalBounds());
        auto panel = getPanel();
        g.setColour(juce::Colour(0xff111f2c));
        g.fillRoundedRectangle(panel.toFloat(), 22.0f);
        g.setColour(juce::Colour(0xff395e70));
        g.drawRoundedRectangle(panel.toFloat().reduced(.6f), 22.0f, 1.2f);
        g.setColour(juce::Colour(0xff56d7e1));
        g.fillRoundedRectangle((float)panel.getX() + 36, (float)panel.getY() + 35, 5.0f, 45.0f, 2.0f);
        g.setColour(juce::Colour(0xfff1faff));
        g.setFont(juce::Font(30.0f, juce::Font::bold));
        g.drawText("LIBERTY", panel.getX()+54, panel.getY()+30, panel.getWidth()-90, 42, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff7acbd6));
        g.setFont(juce::Font(12.0f, juce::Font::bold));
        g.drawText(juce::String::fromUTF8("VOTRE STUDIO. VOTRE LIBERTÉ."), panel.getX()+39, panel.getY()+86, panel.getWidth()-78, 24, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xffe0edf3));
        g.setFont(juce::Font(22.0f, juce::Font::bold));
        g.drawText(juce::String::fromUTF8("Créer une nouvelle session"), panel.getX()+39, panel.getY()+130, panel.getWidth()-78, 36, juce::Justification::centredLeft);
        g.setColour(juce::Colour(0xff9db6c4));
        g.setFont(juce::Font(13.0f));
        g.drawText(juce::String::fromUTF8("Choisissez votre point de départ"), panel.getX()+40, panel.getY()+170, panel.getWidth()-80, 26, juce::Justification::centredLeft);
        const juce::String titles[] = { "SESSION VIDE", "2 PISTES AUDIO", "2 INSTRUMENTS", "2 AUDIO + 2 INSTRUMENTS", "8 AUDIO + 8 INSTRUMENTS" };
        const juce::String descriptions[] = {
            juce::String::fromUTF8("Aucune piste. Un espace entièrement libre."),
            "2 pistes audio pour enregistrer et mixer.",
            "2 pistes d'instruments virtuels pour composer.",
            "2 pistes audio et 2 instruments virtuels.",
            "8 pistes audio et 8 instruments virtuels."
        };
        for (int i=0; i<5; ++i)
        {
            auto card = cardBounds(i);
            g.setColour(juce::Colour(0xff1a2c39));
            g.fillRoundedRectangle(card.toFloat(), 12.0f);
            g.setColour(juce::Colour(0xff365364));
            g.drawRoundedRectangle(card.toFloat().reduced(.5f), 12.0f, 1.0f);
            g.setColour(juce::Colour(0xff58d3dd));
            g.fillRoundedRectangle((float)card.getX()+18, (float)card.getY()+18, 28.0f, 4.0f, 2.0f);
            g.setColour(juce::Colour(0xfff2faff));
            g.setFont(juce::Font(16.0f, juce::Font::bold));
            g.drawFittedText(titles[i], card.reduced(18).withHeight(64).withTrimmedTop(15), juce::Justification::centredLeft, 2);
            g.setColour(juce::Colour(0xffa4bcc9));
            g.setFont(juce::Font(12.0f));
            g.drawFittedText(descriptions[i], juce::Rectangle<int>(card.getX()+18,card.getY()+74,card.getWidth()-36,55),juce::Justification::topLeft,3);
        }
        g.setColour(juce::Colour(0xff6f91a2));
        g.setFont(juce::Font(11.0f));
        g.drawText(juce::String::fromUTF8("LIBERTY  |  STATION AUDIONUMÉRIQUE"),panel.getX()+36,panel.getBottom()-28,panel.getWidth()-72,20,juce::Justification::centred);
    }
    void resized() override
    {
        auto panel = getPanel();
        recentProjectsButton.setBounds(panel.getRight()-212, panel.getY()+128, 174, 34);
        for (int i=0;i<5;++i)
        {
            auto card=cardBounds(i);
            buttons[(size_t)i]->setBounds(card.getX()+14,card.getBottom()-48,card.getWidth()-28,36);
        }
    }
private:
    juce::Rectangle<int> getPanel() const
    {
        const int width=juce::jmin(1000, juce::jmax(540,getWidth()-48));
        const int height=juce::jmin(720,juce::jmax(540,getHeight()-48));
        return juce::Rectangle<int>(width,height).withCentre(getLocalBounds().getCentre());
    }
    juce::Rectangle<int> cardBounds(int i) const
    {
        auto p=getPanel();
        const int gap=16, margin=38;
        const int cw=(p.getWidth()-2*margin-2*gap)/3;
        return {p.getX()+margin+(i%3)*(cw+gap),p.getY()+212+(i/3)*218,cw,200};
    }
    std::function<void(int,int)> onChoose;
    std::function<void(const juce::File&)> onOpenRecent;
    juce::TextButton recentProjectsButton;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
};
class LibertyMainContent final : public juce::Component
{
public:
    LibertyMainContent()
    {
        editor = std::make_unique<MainComponent>();
        menuModel = std::make_unique<LibertyMainMenu>(*editor);
        menuBar = std::make_unique<juce::MenuBarComponent>(menuModel.get());
        menuBar->setLookAndFeel(&menuLookAndFeel);
        // Children inherit the visual theme unless a specialist editor has
        // deliberately installed its own LookAndFeel.
        editor->setLookAndFeel(&menuLookAndFeel);
        addAndMakeVisible(*menuBar);
        addAndMakeVisible(*editor);
        setSize(editor->getWidth(), editor->getHeight() + 30);
        welcome = std::make_unique<LibertyWelcomeScreen>([this](int audio, int instruments)
        {
            if (!editor->configureStartupTracks(audio, instruments))
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                    "Liberty", juce::String::fromUTF8("Impossible de préparer la session."), "OK");
                return;
            }
            welcome->setVisible(false);
            // Defer destruction: this callback runs inside a welcome button's
            // onClick, so deleting the welcome component here is unsafe.
            juce::Component::SafePointer<LibertyMainContent> safeThis(this);
            juce::MessageManager::callAsync([safeThis]
            {
                if (safeThis == nullptr) return;
                safeThis->welcome.reset();
                safeThis->editor->grabKeyboardFocus();
            });
        }, [this](const juce::File& file)
        {
            juce::Component::SafePointer<LibertyMainContent> safeThis(this);
            editor->openRecentProject(file, [safeThis]
            {
                if (safeThis == nullptr) return;
                safeThis->welcome->setVisible(false);
                juce::MessageManager::callAsync([safeThis]
                {
                    if (safeThis == nullptr) return;
                    safeThis->welcome.reset();
                    safeThis->editor->grabKeyboardFocus();
                });
            });
        });
        addAndMakeVisible(*welcome);
        welcome->toFront(false);
    }
    ~LibertyMainContent() override
    {
        if(editor)editor->setLookAndFeel(nullptr);
        if(menuBar)menuBar->setLookAndFeel(nullptr);
    }
    MainComponent& getEditor() const { return *editor; }
    void resized() override
    {
        constexpr int menuHeight = 30;
        menuBar->setBounds(0, 0, getWidth(), menuHeight);
        editor->setBounds(0, menuHeight, getWidth(),
                          juce::jmax(0, getHeight() - menuHeight));
        if (welcome != nullptr) { welcome->setBounds(getLocalBounds()); welcome->toFront(false); }
    }
private:
    LibertyMenuLookAndFeel menuLookAndFeel;
    juce::TooltipWindow precisionTooltips{this,600};
    std::unique_ptr<MainComponent> editor;
    std::unique_ptr<LibertyWelcomeScreen> welcome;
    std::unique_ptr<LibertyMainMenu> menuModel;
    std::unique_ptr<juce::MenuBarComponent> menuBar;
};
class MainWindow final : public juce::DocumentWindow, private juce::KeyListener
{
public:
    explicit MainWindow(juce::String name)
        : juce::DocumentWindow(std::move(name), juce::Colours::black,
                               juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new LibertyMainContent(), true);
        setResizable(true, true);
        // The transport uses fixed groups through x=1230; reserve all eight tools.
        // The last transport group ends at x=1230; keep a 1280px
        // minimum rather than requiring a wider-than-13-inch window.
        setResizeLimits(1280, 600, 10000, 10000);
        // Start maximised within the usable desktop area (macOS menu bar
        // and Dock remain available), like double-clicking the title bar.
        // Do not use kiosk mode or native fullscreen / a separate Space.
        if (const auto* display = juce::Desktop::getInstance()
                                      .getDisplays().getPrimaryDisplay())
            setBounds(display->userArea);
        addKeyListener(this);
        setVisible(true);
        editor().grabKeyboardFocus();
    }
    ~MainWindow() override { removeKeyListener(this); }
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override
    {
        if (handleLibertyArrangementClipKeyPress(key)
            || handleLibertyMidiNoteSelectionKeyPress(key)
            || handleLibertyMidiQuantizeKeyPress(key))
            return true;
        return editor().keyPressed(key);
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (handleLibertyArrangementClipKeyPress(key)
            || handleLibertyMidiNoteSelectionKeyPress(key)
            || handleLibertyMidiQuantizeKeyPress(key))
            return true;
        return editor().keyPressed(key) || juce::DocumentWindow::keyPressed(key);
    }
    void requestClose()
    {
        editor().requestClose([this](bool ok)
        {
            if (ok) juce::JUCEApplication::getInstance()->quit();
        });
    }
    void closeButtonPressed() override { requestClose(); }
private:
    MainComponent& editor() const
    {
        return static_cast<LibertyMainContent*>(getContentComponent())->getEditor();
    }
};
std::unique_ptr<MainWindow>mainWindow;};
START_JUCE_APPLICATION(LibertyApplication)