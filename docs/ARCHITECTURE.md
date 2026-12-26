# Architecture de SectorRig

> **Fork de Ritournelle 1.0** (2026-12-22). Tout ce document décrit la base héritée ; les étapes alpha, bêta et 1.0
> citées plus bas sont celles de Ritournelle. Le plan de SectorRig (entrée audio, amplis, boucles audio, timeline,
> mixage, master) est dans le README. `Looper` et `Performance` gardent des notes, pas de son : les boucles audio
> sont la prochaine étape.

## Le rack (SectorRig)

```
src/rig/          C++ pur, sans Qt, testé par tests/test_rig.cpp
  Dsp.h           filtres, suréchantillonnage ×4, correction passive (circuit de Yeh et Smith), lignes de retard
  Block.h         un boîtier : description (Spec), boutons atomiques, process() sans attente ; le catalogue
  Amps.cpp        amplis (étages triode, correction, étage de puissance, sag) et baffles (filtres, micro, pièce)
  Pedals.cpp      pédales
  Nam.cpp         captures .nam et réponses impulsionnelles, par NeuralAmpModelerCore
  Rig             boîtiers et câbles ; chaque changement fabrique un plan, échangé avec le fil audio par un pointeur
                  atomique ; les plans remplacés reviennent au fil de l'interface, qui les détruit
  Tuner           accordeur (YIN)
src/audio/EngineRig.cpp   entrée -> rack -> mélange avec les sons ; enregistrement par un anneau sans attente
src/ui/RigPanel, RigView  la page d'un instrument (guitare, basse, chant : trois racks) et le dessin du rack
                  rig::fits() (Rig.cpp) dit quel boîtier va à quel instrument
src/rig/Tune      correction de justesse (YIN + TD-PSOLA), en direct (boîtier voice.tune) ou sur un bloc (Engine::correctPitch)
src/rig/Strings.h accordages de la guitare et de la basse ; src/ui/TunerView les montre
src/audio/AsioDevice   pilotes ASIO (Windows), appelé par AudioOutput ; tests/test_asio.cpp fabrique un faux pilote
src/arrange/      C++ pur, testé par tests/test_arrange.cpp
  Wave            un son en mémoire (24 bits, 48 kHz) et son dessin ; lecture et écriture par libsndfile
  Arrange         pistes, blocs, transport, annulation ; la console (Mixdown) sert en direct et à l'export
  AudioLoop       la boucle guitare / basse / chant (son, pas MIDI) : ordres et couches passés au fil audio sans verrou ;
                  "late" = retard aller-retour de la carte, retiré à l'écriture ; tests/test_audioloop.cpp simule un musicien
  Take (Arrange.h)   tout ce qui a été enregistré, utilisé ou non ; useTake() pose une prise de A à B, makePlan() fait les raccords (10 ms)
  Fx, Curve, Source::Group   effets (blocs du rig), automation (lue à chaque bloc de 128) et groupes ; un effet qui retarde est
                  compensé en lisant les clips en avance (Lane::ahead) ; ownPlan() copie boutons et effets pour écrire un fichier
src/rig/Eq        égaliseur précis ("studio.eq", réservé aux pistes) ; eqResponse() donne la courbe dessinée par EqView
src/ui/MixHand    tout bouton du mixage passe par là : tenu en main, son automation attend ; "Écrire" la garde
src/rig/Delay     mesure du retard aller-retour (sons brefs retrouvés par corrélation) ; Engine::roundTrip()
src/audio/EngineArrange.cpp   prises et boucles du clavier -> piste ; l'arrangement dans les projets
src/ui/ArrangePanel, TimelineView, TakesPanel, FxWindow, EqView, Knob   la page des arrangements
src/ui/HomeView, InstrumentModels   l'accueil : instruments construits par le code, rendus en OpenGL 2 (shade() existe
                  en C++ et en GLSL : à garder identiques) ; sans OpenGL, les mêmes cartes en images
```

Une entrée ouverte met la carte à 48 kHz, la fréquence des captures. `AudioOutput` ouvre alors un flux double
(miniaudio). Suite : ASIO sous Windows, boucles audio, réampliquer la prise brute.

Objectif : exploiter 100 % des claviers Arturia, de 25 à 88 touches (MiniLab 3 et 37, KeyLab Essential mk3, KeyLab mk3) (sons choisis depuis le clavier, jeu, boucles, enregistrement
haute qualité) sous Windows 10/11, Linux (Fedora KDE en tête) et macOS (application universelle), en logiciel
libre (GPL-3.0), multilingue, avec mises à jour automatiques par GitHub.

## Principes

- **Libre de bout en bout** : uniquement des bibliothèques libres compatibles GPL-3.0, des formats ouverts
  (SFZ, SF2, FLAC, Ogg Opus), des banques de sons sous licence libre (CC0, CC-BY, GPL ; jamais « NC »).
- **Robuste** : la couche qui parle au clavier est testée sans clavier ; chaque paquet est auto-testé avant
  publication (`--selftest`) ; rien n'est publié si un test échoue.
- **Simple pour l'utilisateur** : le clavier est trouvé tout seul, l'état est toujours affiché en clair
  (« appuyez sur Shift + Pad 3 »…), les mises à jour s'installent en un clic.
- **Ouvert à tous** : 9 langues dès la première version, ajout d'une langue sans programmer, navigation au clavier
  et lecteurs d'écran (noms et descriptions accessibles).

## Couches (état alpha 0.02)

```
src/
  device/    Le clavier
    MidiPorts      noms de ports des 3 systèmes -> ports du MiniLab (C++ pur, testé)
    Identity       demande / réponse d'identité MIDI (C++ pur, testé)
    OledText       texte UTF-8 -> ASCII de l'écran (accents, cyrillique...) (C++ pur, testé)
    DeviceState    messages d'état envoyés par le clavier : programme, banque de pads (C++ pur, testé)
    MiniLabDevice  QObject : branchement / débranchement, décodage en signaux, écran, lumières ; tout clavier que
                   labsupport connaît (MiniLab 3, KeyLab Essential mk3...), famille préférée quand il y en a
                   plusieurs, boutons du KeyLab que labsupport laisse de côté (Metro, Save, Quantize, Undo,
                   Redo...), libellés des boutons sous l'écran (renvoyés après chaque texte)
  audio/     Le son
    Sounds         liste des sons d'une banque, familles General MIDI, notes de batterie des pads (C++ pur, testé)
    Synth          FluidSynth : charge une banque .sf2, joue, rend des échantillons ; y mêle SfzSynth (C++ pur,
                   testé sans carte son)
    SfzSynth       sfizz : un instrument SFZ par canal, chargé par un fil à part, file sans attente vers le fil
                   audio, volume et pan par canal (C++ pur, testé, aussi sous ThreadSanitizer)
    SfzLibrary     les instruments de l'utilisateur : famille devinée d'après les noms, fichiers d'un dossier (C++ pur)
    AudioOutput    miniaudio : liste des sorties, sortie choisie ou par défaut du système (la suit si elle change),
                   tampon (automatique : 256 trames, 128 en exclusif), mode exclusif WASAPI avec repli en partagé,
                   flux stéréo flottant, période mesurée et mesures du fil audio pour le diagnostic (C++ pur, testé)
    Looper         la boucle : couches MIDI, instantanés passés au fil audio sans attente, annuler / rétablir
                   (16 pas), quantification de la dernière couche réversible (C++ pur, testé)
    Performance    une prise : ce que le synthétiseur a reçu (messages MIDI, sons, volume) depuis un état de
                   départ ; collectée sans verrou depuis le fil audio (anneau SPSC) et l'interface (C++ pur, testé)
    Exporter       rejoue une prise hors temps réel sur un synthétiseur à part, à la fréquence du fichier
                   (au-delà de 96 kHz : moitié puis suréchantillonnage ×2, sinc fenêtré Kaiser), écrit FLAC 16/24
                   (tramage TPDF en 16), Ogg Opus, MP3 avec libsndfile (C++ pur, testé)
    EngineProject  projets : l'état de l'Engine en JSON (fichiers .srig et session reprise au lancement)
    Engine         QObject : l'instrument (son du clavier, kit des pads, niveaux, boucle, reprise si la sortie
                   disparaît)
  score/     Les partitions
    Score          notes en temps (noires), deux portées ; texte .rsc des morceaux livrés, lecture d'un fichier
                   MIDI, écriture (orthographe des notes selon l'armure, valeurs, liaisons aux barres) (C++ pur, testé)
    ScoreFiles     bibliothèque (ressources :/scores + dossier de l'utilisateur, index library.json : genre, source,
                   licence, niveau), import, MusicXML et .mxl (Qt, zlib)
    Mutopia        liste des pièces du projet Mutopia (pages piano et clavecin), fiche .rdf, compositeur et genre
  core/      Sans interface (Qt Core)
    UpdateInfo     lecture de l'API GitHub « releases/latest », comparaison des versions (repris de VLCAD)
    Languages      langues proposées, choix selon la langue du système
    TsTranslator   lit directement les fichiers .ts (pas d'étape lrelease sur aucune plateforme)
  ui/        Interface (Qt Widgets)
    MainWindow (voyants du transport toutes les 25 ms, boutons sous l'écran des KeyLab), AudioOutputDialog
    (sortie, tampon, exclusif, latence mesurée), SfzDialog (instruments SFZ : ajout, famille, retrait), SfzLibraryDialog (bibliothèque d'instruments libres),
    SoundPanel (sons, kit, niveaux ; « (SFZ) » et le chargement), LoopPanel (boucle), TrackView (pistes), VuMeter, SurfaceView (le MiniLab dessiné en direct), DiagnosticDialog,
    ScorePanel (partitions : niveau, genre, recherche), FreeLibraryDialog (réception d'une bibliothèque libre, Qt Network),
    Updater, Dialogs, Translation
third_party/
  labsupport     protocole des MiniLab 3 et 37 et des KeyLab (BSD-2-Clause) ; MiniLab 37, voyants des boutons et
                 libellés des boutons sous l'écran ajoutés, pads du KeyLab mk3 corrigés par SectorRig (voir
                 UPSTREAM.txt)
  rtmidi         RtMidi 6.0.0 (ALSA, CoreMIDI, Windows MM), inchangé
  miniaudio      miniaudio 0.11.26 (WASAPI, DirectSound, Core Audio, PulseAudio / PipeWire, ALSA), inchangé
  sfizz          sfizz 1.2.3 (BSD-2-Clause) et ses sous-modules, allégé de ses tests et outils (143 Mo -> 25 Mo) ;
                 trois corrections (alias en double refusé par vcpkg, table SIMD remplie une fois, drapeaux de fils
                 atomiques), voir UPSTREAM-RITOURNELLE.txt ; compilé en bibliothèque statique par cmake/Sfizz.cmake (sans JACK
                 ni libsndfile, runtime DLL sous Windows, processeur nommé sous macOS)
  generaluser-gs licence de la banque GeneralUser GS (la banque est téléchargée par CMake, SHA-256 vérifié)
```

**Fils d'exécution.** RtMidi livre les messages sur son propre fil ; `MiniLabDevice::onMidi` les copie et les
passe au fil de l'interface (`QMetaObject::invokeMethod`, connexion différée). Tout le reste se passe sur le fil
de l'interface. Le son a son propre fil temps réel (miniaudio) qui ne fait que `Synth::render` : les événements
(notes, contrôleurs, choix de son) partent du fil de l'interface vers FluidSynth, dont l'API est protégée pour
être appelée de plusieurs fils (`synth.threadsafe-api`). Le fil audio ne voit le synthétiseur que par un pointeur
atomique, mis à nul avant chaque ouverture de la sortie : le synthétiseur peut être refait (autre fréquence
d'échantillonnage) sans risque.

**Pourquoi miniaudio et pas RtAudio** : le premier essai sous Windows avec RtAudio 6.0.1 (WASAPI) donnait un son
haché (notes reprises toutes les ~0,5 s, accords égrenés) alors que le synthétiseur seul, testé en temps réel,
était correct. miniaudio a une couche WASAPI éprouvée, suit le changement de sortie par défaut, et sous Linux
charge PulseAudio / ALSA à l'exécution (aucun paquet de développement, AppImage plus simple).

**Pourquoi RtMidi et labsupport dans le dépôt** (et pas via vcpkg / paquets) : mêmes versions partout, aucune
différence de noms de ports entre distributions, compilation universelle macOS sans souci, et labsupport n'est
pas empaqueté.

## Feuille de route

1. **alpha 0.01 — fondations** (fait) : détection, vue en direct, écran et pads, diagnostic MIDI, 9 langues,
   CI 3 plateformes, mises à jour.
2. **alpha 0.02 — premiers sons** (fait) : miniaudio sur la sortie par défaut, FluidSynth + GeneralUser GS,
   choix du son avec l'encodeur principal et affichage sur l'écran du MiniLab, pads = batterie, faders = niveaux.
   **Suite du son** : lecteur SFZ avec [sfizz](https://github.com/sfztools/sfizz) (BSD-2). Étapes : (1) sfizz
   compilé et testé sur les trois systèmes (`tests/test_sfz.cpp` : hauteur des notes, conversion de fréquence,
   fin des voix, note placée dans un bloc) — fait, à confirmer par la CI Windows et macOS ; (2) `SfzSynth` — fait :
   une instance sfizz par canal, chargée par un fil à part, mélangée à FluidSynth dans `Synth` (une note va au
   moteur prêt du canal ; relâchements, contrôleurs et pitch bend aux deux, aucune note ne reste coincée) ; les
   appels des autres fils passent par une file que le fil audio vide sans jamais attendre ; l'instrument remplacé
   finit ses notes ; volume (CC 7) et pan (CC 10) appliqués par canal ; testé avec ThreadSanitizer et
   AddressSanitizer ; (3) les sons SFZ dans la liste — fait : ajout de fichiers ou d'un dossier (SfzDialog), famille
   devinée d'après les mots des noms de fichier et de dossier (SfzLibrary, règles des plus étroites aux plus larges)
   puis modifiable, chaque instrument en tête de sa famille, gardés dans les réglages, les projets (rajoutés si le
   fichier est là, sinon un son de la même famille) et les prises (PerfEvent::sfz, un numéro par fichier) ; niveau
   +3 dB, mesuré contre le piano de GeneralUser GS ; (4) l'Exporter avec sfizz — fait avec (3) (hors ligne, rendu à
   la fréquence du fichier) ; (5) le gestionnaire
   de bibliothèque (téléchargement à la demande, licence affichée, jamais « NC »). Le catalogue est fait
   (data/sfz-catalog.json, tools/sfz-catalog) : 52 instruments de Freepats, de sfzinstruments (Karoryfer,
   MTG, Salamander…) et VSCO 2 CE (orchestre), chacun figé sur un commit et téléchargé en zip GitHub, vérifié après décompression par une
   empreinte de son contenu (fichier par fichier, insensible à la façon dont GitHub refait le zip) ; licences lues
   dans chaque dépôt ; chargement dans sfizz et niveau mesurés ; dépôts dont git abîme les échantillons écartés.
   L'application — fait (bêta 0.9) : `SfzCatalog` (Qt Core, testé seul par `tests/test_sfzcatalog.cpp`) lit le
   catalogue intégré (`:/data/sfz-catalog.json`), décompresse un zip par morceaux (stocké ou deflate, ZIP64,
   descripteurs de données ; taille et CRC de chaque fichier vérifiés ; chemins qui sortiraient du dossier, liens
   symboliques et entrées hors du dossier racine refusés), calcule l'empreinte du contenu comme `make_catalog.py`,
   installe à côté (`<id>.part`) puis remplace l'ancien dossier, avec une note `sectorrig-installed.json` (commit,
   empreinte). `SfzLibraryDialog` télécharge un instrument à la fois (QNetworkAccessManager, fichier `.zip.part`),
   décompresse dans un fil, ajoute les programmes au moteur avec leur nom et leur famille (`Engine::addSfzSounds`)
   et supprime (`Engine::removeSfzIn`). Les 52 instruments vérifiés depuis des zips faits par `git archive` (ce que
   sert GitHub). Niveaux (bêta 0.10) : un gain par programme dans le catalogue (`gain_db`, mesuré contre le son
   General MIDI de sa famille sur les 50 ms les plus fortes, voir tools/sfz-catalog/README.md), porté par
   `Sound::gainDb`, gardé dans la liste et les projets, appliqué par `SfzSynth` à chaque instrument (celui qui
   s'en va garde le sien), table par fichier (`sfzGainDb`) pour que l'export l'applique aussi ; réglable dans
   SfzDialog. Listes de sons (bêta 0.10) : `Engine::soundLists` (réglages, tableau `soundLists`), `browsed()` donne
   ce que l'encodeur parcourt (la liste active, sinon tout) ; SoundPanel les montre, cherche par numéro ou nom.
   Kits SFZ (1.0) : famille `Sound::kDrumKitCategory`, `Sound::isKit()` ; `Synth::drumKits()` les met en tête ; une
   table des correspondances de notes par fichier (`sfzNoteMap`, `drum_map` du catalogue) que `SfzSynth` applique à
   chaque instrument (celui qui s'en va garde la sienne) ; `findKit` garde le kit des pads, sinon un kit de la banque.
   La réverbération des sons SFZ
   pourra passer par l'effet fverb de sfizz ; il n'a pas de chorus.
   **bêta 0.1** (fait) : banque *Ritournelle 80s* calculée à la compilation (`tools/synthbank` : ondes à bande
   limitée en boucles exactes, FM à deux opérateurs, filtre et enveloppes SoundFont, couches désaccordées,
   niveaux mesurés contre GeneralUser GS), réglages du son sur les encodeurs 3 à 8 (modulateurs par défaut de
   FluidSynth sur les contrôleurs GM2 74, 71, 73, 72, 76, 77), projets JSON et session reprise au lancement.
3. **Bibliothèque** : gestionnaire de banques libres téléchargées à la demande (pas dans l'installateur), avec
   licence et attribution affichées : Salamander Grand Piano, Splendid Grand Piano, VSCO 2 CE, VCSL,
   jRhodes3d, kits Hydrogen, GeneralUser GS… (licence vérifiée une par une).
4. **Looper** — **alpha 0.03** (fait) : boucle MIDI de longueur libre (démarrée par la première note, fermée par
   Rec ou Play), jusqu'à 8 couches superposées, chacune avec son son, coupables, annuler ; rendu précis à
   l'échantillon dans le fil audio, notes placées là où elles ont été entendues (latence de sortie retirée) ;
   transport sur Shift + Pads 4-7. **alpha 0.05** (fait) : boucles en mesures (tempo, tap tempo Shift + Pad 8,
   décompte d'une mesure, fermeture automatique, métronome dans le fil audio), vue des pistes, vumètre.
   **bêta 0.7** (fait) : rétablir une couche annulée, quantifier la dernière (double croche d'un temps, ou
   seizième de la première prise pour une boucle libre ; chaque note garde sa durée ; à nouveau : comme jouée).
   **Suite** : couches audio.
5. **Enregistrement** — **alpha 0.07** (fait) : prises rejouées hors temps réel (pas de capture de la carte son),
   FLAC 16/24 bits de 44,1 à 192 kHz, Ogg Opus, MP3 (libsndfile), export de la boucle sans blanc, nommage
   automatique. **Suite** : normalisation, export piste par piste.
6. **Réglages du clavier** : programmes User (protocole établi par sysex-controls), courbes de vélocité.
7. **Plus tard** : Ableton Link, effets (réverbération, délai), autres claviers Arturia gérés par labsupport
   (KeyLab mk2), arabe (écriture de droite à gauche), chinois traditionnel.

## L'album (SectorRig, bêta 0.7)

`src/arrange/Album` (C++ pur) : les morceaux sont des WAV 24 bits/48 kHz lus dans leur fichier (`openMapped`, aucune copie en
mémoire). Un `Arrange` à une seule piste les joue : chaque morceau entre dans la chaîne à -18 LUFS, puis une courbe de volume
l'amène à sa puissance, puis le limiteur (`Loudness.h`, crête réelle). `Mastered` est une copie figée qui mesure et écrit sur
un autre fil, avec le même son (`test_album` compare les deux). Les morceaux commencent sur un multiple de 640 images : 588 à
44,1 kHz, un secteur de CD. `AlbumFiles` : passage à 44,1 kHz, bruit de dispersion en 16 bits, étiquettes FLAC et ID3, feuille
CUE. `src/audio/AlbumStudio` : mesures en arrière-plan, lecture, disque de référence, fichier `.srigalbum` enregistré tout seul.
`src/ui/AlbumPanel` et `AlbumView` : la page.

## Les vinyles (SectorRig, bêta 0.10)

`src/arrange/Vinyl` (C++ pur, `test_vinyl` sur un disque fabriqué) : `findTracks` compare le niveau (20 fois par seconde, entre
120 Hz et 5 kHz) au bruit de fond du disque ; `cleanSide` prédit chaque échantillon d'après les 32 précédents : ce que la
musique n'explique pas est un clic, et les quelques échantillons touchés sont redessinés (moindres carrés), les autres restent
identiques ; `RunOut` reconnaît le dernier sillon. `src/audio/VinylStudio` (`test_vinylstudio`) : quand la page est affichée,
`Engine::onInput` lui donne l'entrée stéréo telle quelle, sans ampli ; un fil écrit le WAV (en-tête mis à jour toutes les 5 s).
Lecture, découpe et nettoyage en arrière-plan ; la copie nettoyée est dans le dossier de cache, l'original n'est jamais modifié.
Fichier `.srigvinyl` à côté des faces, dans Musique/SectorRig/Vinyl. `src/ui/VinylPanel` et `VinylView` : la page.

## Les deux boucles ensemble (SectorRig, bêta 0.8)

`audio/Looper` (messages du clavier) et `arrange/AudioLoop` (son des instruments) tournent dans le même appel de la sortie son.
À chaque tampon, `Engine` donne au premier le temps qui reste avant que l'autre puisse donner le départ (`setLead`), puis au
second la place du premier (`Pace`). Une nouvelle boucle suit l'autre (`Follow` : une unité, mesure ou tour). La boucle de son
compte ses tours en fraction exacte de celle du clavier : un tour dure une image de plus ou de moins de temps en temps, sans
jamais dériver (`test_together`).

## Langues

Texte source en anglais dans le code (`tr()`), un fichier `.ts` par langue, lu directement par
`TsTranslator`. `tools/i18n/ts_tool.py` tient les fichiers à jour (`update`) et le test `translations` vérifie
qu'aucun `%1` ou balise n'est perdu (`check`). Changement de langue immédiat, sans redémarrer.
L'écran du MiniLab n'affichant que de l'ASCII, les textes qui lui sont destinés sont translittérés
(`OledText`), avec repli sur l'anglais quand c'est impossible (chinois, japonais).

## Publication

Identique à VLCAD (voir `PUBLIER.md`) : numéro de version dans `CMakeLists.txt`, push sur `main`, GitHub Actions
compile, teste, auto-teste les paquets et publie. Mises à jour : installateur Inno Setup (Windows, multilingue),
AppImage remplacée sur place (Linux), image disque ouverte dans le Finder (macOS).
