# Changelog / Journal des versions

Each section `## <label> — <date>` becomes the text of the GitHub release and of the "Update available"
window. / Chaque section devient le texte de la version sur GitHub et de la fenêtre « Mise à jour disponible ».

## beta 0.10 — 2026-12-26

- New page, *Vinyl*: record a side of a record in stereo, straight from the input, with advice on the level. / Nouvelle page
  *Vinyles* : on enregistre une face en stéréo, directement depuis l'entrée, avec des conseils sur le niveau.
- The songs are found by themselves; drag their edges, cut, join, or say how many the sleeve lists. / Les morceaux sont trouvés
  tout seuls ; on tire leurs bords, on coupe, on joint, ou on dit combien la pochette en annonce.
- *Paste the titles*: the list copied from a page, numbers and lengths taken out. / *Coller les titres* : la liste copiée
  depuis une page, sans les numéros ni les durées.
- Clicks and crackles redrawn from the music around them (three strengths), rumble under 20 Hz removed; compare with *As
  recorded* while it plays. The recording is never changed. / Clics et craquements redessinés d'après la musique autour (trois
  forces), grondement sous 20 Hz retiré ; comparaison avec *Tel qu'enregistré* pendant l'écoute. L'enregistrement n'est jamais
  modifié.
- Files: FLAC (24 bits/48 kHz or 16 bits/44.1 kHz) and MP3, one a song, with titles, numbers and sleeve. / Fichiers : FLAC
  (24 bits/48 kHz ou 16 bits/44,1 kHz) et MP3, un par morceau, avec titres, numéros et pochette.

## beta 0.9 — 2026-12-25

- *Count-in*, next to *With the arrangement*: a bar of metronome to get ready, then the recording begins at the playhead, even
  at the very start of the song. / *Décompte*, à côté de *Avec l'arrangement* : une mesure de métronome pour se préparer, puis
  l'enregistrement commence à la tête de lecture, même au tout début du morceau.
- *Only bars* from bar 1: there is now a bar of metronome before it too. / *Seulement les mesures*, à partir de la mesure 1 :
  il y a maintenant une mesure de métronome avant, là aussi.
- A clip moved or duplicated on its track takes its automation with it (volume, effects...). *Arrangement* menu to turn it
  off. / Un clip déplacé ou dupliqué sur sa piste emporte son automation. Menu *Arrangement* pour s'en passer.
- macOS: the builds ask for the kind of Mac that GitHub does lend. / macOS : les compilations demandent le type de Mac que
  GitHub prête vraiment.

## beta 0.8 — 2026-12-24

- The loop of the keyboard and that of the guitar, the bass and the voice now play as one: started and stopped together,
  whichever page you are on. / La boucle du clavier et celle de la guitare, de la basse et du chant n'en font plus qu'une :
  elles partent et s'arrêtent ensemble, quelle que soit la page.
- A new loop is made on the one that is there, in either order: it begins with it and lasts a whole number of its bars, or of
  its turns when it is free; press Rec a little early or late, it closes in the right place. / Une nouvelle boucle se cale
  sur celle qui existe, dans un sens comme dans l'autre : mêmes mesures, ou tours entiers ; Rec un peu trop tôt ou trop
  tard, elle se ferme au bon endroit.
- They do not drift apart, even at a tempo that is not a whole number. *With the keyboard* / *With the instruments* turns this
  off. / Elles ne se décalent pas avec le temps. *Avec le clavier* / *Avec les instruments* pour les séparer.
- macOS: the Intel image is published as soon as it is ready; it also runs on Apple Silicon, with Rosetta 2. The universal one
  takes its place when it comes. / macOS : l'image Intel est publiée dès qu'elle est prête ; elle marche aussi sur Apple
  Silicon grâce à Rosetta 2.

## beta 0.7 — 2026-12-24

- A sixth card, *Album*: the finished mixes in their order, with silences, fades and overlaps. *Put the mix in the album*, on
  the *Arrangements* page, adds the project open now; again after a change, it takes the place of the earlier mix. WAV, FLAC
  and MP3 files too. / Une sixième carte, *Album* : les mixages terminés, dans l'ordre, avec silences, fondus et
  enchaînements. *Mettre le mixage dans l'album* y envoie le projet ouvert, et le remplace après une retouche.
- One mastering for all the songs: precise equalizer, three-band compressor, stereo width, any other effect, and a limiter
  that holds the true peak. Six styles to start from. / Un mastering commun : égaliseur, compresseur trois bandes, largeur
  stéréo, limiteur sur la crête réelle. Six styles de départ.
- Each song is measured and brought to its loudness (-16 to -9 LUFS); the quiet ones stay quieter, as much as you choose. /
  Chaque morceau est mesuré et amené à son volume ; les titres calmes restent plus calmes, à votre goût.
- *Before* and *Reference*: compare with the mixes alone, or with a disc you like, always as loud. / *Avant* et *Référence* :
  comparer avec les mixages seuls ou avec un disque, toujours à volume égal.
- *Export the album*: a file a song for the platforms, the image of the CD and its CUE sheet (titles, ISRC), MP3 with cover, and a
  report of what was measured. / *Exporter l'album* : plateformes, image CD et feuille CUE, MP3, et un rapport des mesures.
- The three-band compressor and the stereo width are also there for the tracks of a project. The limiter of the mix now holds
  the true peak too. / Ces deux effets servent aussi sur les pistes d'un projet.

## beta 0.6 — 2026-12-23

- Effects on every track: the button *FX* of the mixing desk. All those of the instruments, and a new precise equalizer: two
  cuts, two shelves and three bells, dragged on the curve over the live spectrum. / Effets sur chaque piste (bouton *FX*), dont
  un nouvel égaliseur précis qui se règle sur sa courbe.
- Automation of any knob, of the desk or of an effect: the little curve at the head of a track shows its lines, a click puts a
  point. With *Write*, what you do with the faders while it plays is kept. / Automation de n'importe quel bouton : tracée à la
  souris, ou écrite en bougeant les faders pendant la lecture (*Écrire*).
- Groups: several tracks through one fader and the same effects. / Groupes de pistes, avec leur fader et leurs effets.
- *Export each track by itself*: 32-bit WAV files that add up to the mix. / *Exporter chaque piste séparément*.
- macOS: the builds GitHub had no machine for are started again by themselves. / macOS : relance automatique des compilations.

## beta 0.5 — 2026-12-23

- Everything recorded with the guitar, the bass, the voice and the keyboard is found on the *Arrangements* page, in the list
  *Takes*: listen, drag onto a track, put back in its place, mark the good ones. Earlier recordings too. / Tout ce qui est
  enregistré sur les pages des instruments se retrouve dans la liste *Prises* de la page *Arrangements*.
- Several takes on one track: show them under it, drag along one to hear it there. The joins do not click, and no take is ever
  lost. / Plusieurs prises par piste : on choisit le meilleur de chacune à la souris, sans clic aux raccords.
- *Only bars ... to ...*: a passage again, from one bar before, stopping by itself; *Take after take* until you say stop. /
  *Seulement les mesures* : refaire un passage, prise après prise.
- *Timing...*: measures the real delay of the sound card, so that takes and loops fall exactly on the tracks. / *Calage...* :
  mesure le vrai retard de la carte son.
- Choose the track a recording is for. A clip cut in two and not moved is heard as if it had not been cut. / Choix de la piste
  à enregistrer.

## beta 0.4 — 2026-12-23

- The loop with the guitar, the bass and the voice: at the foot of their pages, the same loop for the three, up to 12
  layers. Free length, or in bars with a count-in; start at the first note; undo and redo; mute and volume of each layer. /
  La boucle à la guitare, à la basse et au chant : la même pour les trois, jusqu'à 12 couches.
- R (Rec), Space (play, stop), Ctrl+Z; the pedal of the keyboard and its Rec, Play, Stop and Loop buttons too. / R, Espace,
  Ctrl+Z ; la pédale du clavier et ses boutons aussi.
- Layers fall where they were heard: the delay of the sound card is taken off. The loop closes without a click. / Chaque
  couche tombe là où on l'a entendue, et la boucle se ferme sans clic.
- *Loop → arrangement*: each layer on its own track. The loop is kept in projects. / *Boucle → arrangement* : chaque couche
  sur sa piste. La boucle est gardée dans les projets.

## beta 0.3 — 2026-12-23

- ASIO on Windows (*Sound output and latency*): the outputs and the inputs of the card through its own driver, its window of
  settings, any pair of inputs. / ASIO sous Windows : sorties et entrées de la carte par son propre pilote.
- Pitch correction for the voice ("autotune"): key, scale, speed (from discreet help to the robot), transposition, timbre;
  live on the Vocals page, or afterwards on a clip of the arrangement (right click > *Correct the pitch*). Live, it holds the
  voice back by 15 to 36 ms. / Correction de justesse de la voix, en direct ou après coup sur un bloc de l'arrangement.
- Tuner for the guitar (6, 7 or 8 strings) and the bass (4, 5 or 6): standard at first, lower, drop and open tunings, a
  reference other than 440 Hz, silence while tuning. / Accordeur pour la guitare et la basse, avec le nombre de cordes et le
  type d'accordage.
- The note shown no longer jumps an octave up on some low notes. / La note affichée ne saute plus à l'octave sur certains
  graves.

## beta 0.2 — 2026-12-22

SectorRig becomes a program of its own: you first choose your instrument, and each one has its page. / SectorRig devient un
logiciel à part entière : on choisit d'abord son instrument, et chacun a sa page.

- Home screen: a ring of cards in 3D (OpenGL), an instrument on each; left and right or the wheel to choose, Enter or a
  click to go in, Esc to come back. / Accueil : un carrousel de cartes en 3D, un instrument sur chacune.
- Guitar and bass apart: the guitar has 13 amplifiers, 8 cabinets and 21 pedals; the bass its own 5 amplifiers (3 new),
  5 cabinets (2 new) and 13 pedals, with a drive that keeps the low end and a preamp. / Guitare et basse séparées, chacune avec
  son matériel.
- Vocals: 3 microphone preamps, de-esser, doubler, plate reverb, radio, 9 presets. / Le chant, avec son matériel.
- Arrangements: recordings come there by themselves, each on its track; move, cut, fade, duplicate, undo; sound files;
  metronome; a part repeated; the loop and the recordings of the keyboard too. / Arrangements : les enregistrements y arrivent
  tout seuls, chacun sur sa piste ; boucle et enregistrements du clavier aussi.
- Record while the other tracks play. / Enregistrer pendant que les autres pistes jouent.
- Mixing desk (volume, pan, EQ, compressor, reverb, echo) and master (EQ, compressor, limiter, LUFS); export to FLAC, WAV,
  MP3 or Opus. / Table de mixage et master ; export en FLAC, WAV, MP3 ou Opus.
- A dark look of its own. The rig of a beta 0.1 project goes to the guitar. / Une apparence sombre à lui. Le rack d'un projet
  bêta 0.1 va à la guitare.
- Known limits: no ASIO on Windows yet; the loop does not record guitar, bass or voice yet; a recording made over other
  tracks can be a few milliseconds off, depending on the sound card (move its clip with the Alt key held). / Limites connues :
  pas encore d'ASIO ; la boucle n'enregistre pas encore guitare, basse et chant ; une prise jouée sur d'autres pistes peut
  être décalée de quelques millisecondes selon la carte son (déplacez son bloc, touche Alt maintenue).

## beta 0.1 — 2026-12-22

The first published version of SectorRig: what Ritournelle 1.0 does for keyboards, and a new Guitar / bass tab. It is
a beta: the amplifiers have been measured and tested with a synthetic guitar, tell us how yours sounds. / La première
version publiée : tout Ritournelle 1.0 pour les claviers, et un nouvel onglet Guitare / basse. C'est une bêta : les
amplis ont été mesurés et essayés avec une guitare synthétique, dites-nous comment sonne la vôtre.

- Input of the sound card (one jack or both), gain, level, tuner. / Entrée de la carte son, gain, niveau, accordeur.
- A rig wired by hand: 15 amplifiers with up to 9 knobs, 11 cabinets, 21 pedals, a mixer to join two ways; cables pulled
  from jack to jack, boxes dropped on a cable, one switch each. / Un rack câblé à la main : 15 amplis, 11 baffles,
  21 pédales, un mélangeur.
- Neural Amp Modeler captures (.nam) and impulse responses (.wav). / Captures NAM et réponses impulsionnelles.
- 12 presets, and your own; the rig is kept in projects. / 12 presets, plus les vôtres ; le rack est gardé dans les projets.
- Recording to 24-bit FLAC, the sound of the rig and the guitar alone. / Enregistrement en FLAC 24 bits, le son du
  rack et la guitare seule.
- Opens Ritournelle's projects (`.rit`). / Ouvre les projets de Ritournelle (`.rit`).
- Known limits: no ASIO on Windows yet (WASAPI: choose the exclusive mode in File > Sound output and latency); the
  loop records the keys, not yet the guitar. / Limites connues : pas encore d'ASIO sous Windows (WASAPI : choisissez
  le mode exclusif dans Fichier > Sortie son et latence) ; la boucle enregistre le clavier, pas encore la guitare.

## alpha 0.00 — 2026-12-22

The base of SectorRig, a fork of Ritournelle 1.0 (commit 7a3fcfa). Not published as a release. / La base de
SectorRig, fork de Ritournelle 1.0. Pas publiée comme version.

- New name, new logo, own settings, installer and updates: SectorRig and Ritournelle live side by side. /
  Nouveau nom, nouveau logo, réglages, installateur et mises à jour séparés de Ritournelle.
- Projects are saved as `.srig`; those of Ritournelle (`.rit`) are imported, never overwritten by Save. / Projets
  en `.srig` ; ceux de Ritournelle s'importent sans être écrasés.

# Ritournelle, before the fork / avant le fork

## 1.0 — 2026-12-14

The first finished version: playing, sounds (General MIDI, 80s synths, SFZ instruments and their free library),
the loop, recordings and exports, scores, projects, nine languages, automatic updates, on Windows, Linux and
macOS. The MiniLab 37 and the KeyLabs remain marked as being tested until they are tried on the devices. / La
première version finie ; MiniLab 37 et KeyLab toujours marqués « en test » tant qu'ils n'ont pas été essayés.

- SFZ drum kits on the pads: an SFZ instrument of the "Drum kit (pads)" family is offered in the pads' drum kits,
  at their head (and on the keys, one drum per key, like the bank's kits). The library's kits (Colombo, Muldjord,
  Gogodze Phu) come as kits, mapped to the General MIDI drum notes the pads play (kick, snare, hi-hats, toms,
  cymbals), each at the level of the standard kit; those installed before become kits. A file whose name says
  "kit" or "drums" is guessed as a kit. The kit chosen is kept between sessions and in projects; an SFZ kit
  removed gives a kit of the bank back. / Kits de batterie SFZ sur les pads.
- Version shown as "1.0" (no longer "beta"). / Version affichée « 1.0 ».

## beta 0.10 — 2026-12-14

- Lists of sounds (above the sounds: Show "All the sounds", or a list of your own: favourites, a song...): made,
  renamed and removed from the "..." button; a sound added with "Add to a list" or a right click, moved up or
  down, taken out. While a list is shown, the encoder of the keyboard (and Previous / Next, the family buttons)
  go through its sounds only, in its order. Kept between sessions. / Listes de sons (favoris, un morceau...) :
  l'encodeur du clavier ne passe plus que par les sons de la liste affichée.
- Find a sound by its number (274) or its name, in a box above the sounds: the list narrows as you type; a number
  is chosen after a short pause (or Enter). / Trouver un son par son numéro ou son nom.
- Scores: the space bar pauses the piece and plays it again from there (Pause / Resume button); on the Loop tab it
  still plays or stops the loop. / Partitions : la barre d'espace met en pause et relance.
- SFZ instruments at the level of the other sounds: each catalogue instrument has its gain, measured against the
  General MIDI sound of its family (the loudest 50 ms of a note), applied wherever it plays (keys, loop, exports)
  and given to those already installed; a Level column in the SFZ instruments window to change it, heard at once.
  / Instruments SFZ au niveau des autres sons ; niveau réglable dans la fenêtre des instruments SFZ.

## beta 0.9 — 2026-12-09

- Free SFZ instruments (File > Free SFZ instruments, also from the SFZ instruments window): a library of 52
  instruments, 86 sounds (Freepats, Karoryfer, MTG, Salamander, Splendid, VSCO 2 Community Edition...), sorted by
  family with their installed size, licence and the credit to give. Check them one by one, or the light selection
  (38 instruments, 354 MB), or everything (about 6 GB), and install: each one is downloaded from its authors'
  repository on GitHub, unpacked in pieces (never whole in memory), checked file by file against the catalogue (an
  instrument that differs is not installed), then added to the list of sounds in its family. Free space checked
  first; the window can be closed while it works; Stop leaves nothing behind. Installed in Ritournelle's data
  folder, or one you choose; removed from the same window. / Bibliothèque d'instruments SFZ libres, installés en
  un clic : sélection légère (354 Mo) ou tout (environ 6 Go), vérifiés, rangés par famille, supprimables.
- The SFZ instruments window remembers the last folder again (the list's settings wiped it). / La fenêtre des
  instruments SFZ retient de nouveau le dernier dossier.

## beta 0.8 — 2026-12-09

- SFZ instruments (File > SFZ instruments): sampled instruments added from their .sfz files or a whole folder,
  played by sfizz 1.2.3 (vendored, built on the three systems). Each one is a sound of the list, at the head of its
  family: guessed from the words of its file and folder names (Bassoon is a reed, not a bass; Harpsichord a piano,
  not a harp), changeable. Mixed with FluidSynth on the same output, one instrument per channel (keys and each loop
  layer), loaded without stopping the sound, the old one finishing its notes; channel volume and pan applied;
  level matched to the General MIDI sounds. Kept in the settings, in projects (added back on another computer if
  the file is there, else a sound of the same family) and in recordings (exported as heard). / Instruments SFZ.
- Where to find free SFZ instruments: https://sfzinstruments.github.io (check each licence), also linked from the
  window; a catalogue to download them from Ritournelle comes next. / Où trouver des instruments SFZ libres : lien
  ci-dessus, aussi dans la fenêtre ; un catalogue à télécharger depuis Ritournelle arrive ensuite.

## beta 0.7 — 2026-12-08

- Sound output and latency (File menu): the output (the system's default, followed when it changes, or one chosen),
  the buffer (automatic by default: 256 frames, 128 in exclusive mode; or 64 to 1024), WASAPI exclusive mode on
  Windows (back to shared mode, said so, when the system refuses), the latency obtained and the period measured on
  the audio thread, with a verdict; also in the diagnostic. / Sortie son et latence au choix, latence mesurée.
- The loop: Redo brings back the last layer undone (16 steps, even the whole loop after its last layer was undone);
  Quantize places the notes of the last layer on the beat (a sixteenth of a beat for a loop in bars, of the first
  recording for a free one), each note keeping its length; pressed again, they are back as played. Loop menu,
  Ctrl+Y / Ctrl+Shift+Z and Ctrl+U, and the Redo and Quantize buttons of the KeyLabs. / Rétablir et quantifier.
- Transport lamps on the four keyboards: Play green while the loop runs, Record red while it records, Stop lit when
  stopped, Metro beating time (Tap on the MiniLabs), Undo and Redo lit when there is something to undo or redo.
- The buttons under the KeyLabs' display, labelled on it: family before or after, drum kit before or after
  (KeyLab mk3: and the same loudness for every key, bottom row). From Arturia's FL Studio scripts; added to the
  vendored labsupport (cs_soft_labels, test vectors). / Boutons sous l'écran des KeyLab, avec leurs libellés.

## beta 0.6 — 2026-12-08

- Arturia MiniLab 37 too, from Arturia's own FL Studio and Logic Pro scripts for it (no unit tested yet): found by
  its "MiniLab 37 DAW" and "MiniLab 37 MIDI" ports (controls on the first, keys on the second), drawn with its 37
  keys and its pads in two rows of four; its Transport pads (Record, Play, Stop, Loop, Metro, Tap) work the loop;
  a status message when it is not in DAW mode (Shift + the Prog pad). Added to the vendored labsupport (noted in
  its UPSTREAM.txt, test vectors). / MiniLab 37 aussi, d'après les scripts d'Arturia.
- A control that also comes on a keyboard's keys port is taken once only, from its controls port.
- The KeyLab Essential 88 mk3: the same controls as the 49 and 61 (one Arturia script for the three), drawn with its
  88 keys.

## beta 0.5 — 2026-12-08

- Arturia KeyLab 49/61/88 mk3 too: found by itself, its controls on its "DAW" port and its keys on its "MIDI" port
  (both opened), its endless knobs moving the value from where it is, its 12 pads (1-8: drums, 9-12: loop layers
  1-4), its Tap, Metro, Save, Undo buttons; touching a knob or fader no longer plays anything.
- The keyboard drawn is the one plugged in, with its keys: 25, 49, 61 or 88 (the 88 from A0 to C8), its pads (8 of a
  bank, or the KeyLab mk3's 12), nothing to choose; Keyboard > Controller only when several are plugged in.
- Checked against Arturia's own DAW scripts (FL Studio) for the MiniLab 3, the KeyLab Essential mk3 and the KeyLab
  mk3: every control number, pad note, display and light message. Two fixes from them: the KeyLab mk3's Save,
  Quantize, Undo and Redo are CC 41-44 (40-43 on the Essential), and its pad lights start 00 02 03 (labsupport sent
  04 02 03). / Vérifié avec les scripts DAW d'Arturia pour les trois claviers ; deux corrections pour le KeyLab mk3.
- The status message for a KeyLab out of its DAW program tells about its Prog button.

## beta 0.4 — 2026-12-06

- Arturia KeyLab Essential 49/61/88 mk3, to be confirmed on the device (labsupport's protocol, from Arturia's
  manual, public scripts and owners' reports): found by itself and put in its DAW program; drawn in the window with
  its 49 keys, 9 knobs, 9 faders and 2 rows of pads; faders 5-9: volume of loop layers 1-5; Record, Play, Stop,
  Undo, Metronome, Tap and Save buttons; pad colours sent again when the bank changes. / Arturia KeyLab Essential
  mk3, à confirmer sur l'appareil : reconnu tout seul et mis en programme DAW, dessiné avec ses 49 touches, 9
  potentiomètres, 9 faders ; faders 5 à 9 : volume des couches 1 à 5 ; boutons Record, Play, Stop, Undo,
  Metronome, Tap et Save.
- Keyboard > Controller: which keyboard to take when both are plugged in (automatic: the MiniLab 3 first).
- MIDI diagnostic: every MIDI port of the system in its header, "Mark" lines between the steps of a test, and the
  keyboard's other ports listened to on request; docs/TEST-KEYLAB.md, the test to run on a new keyboard.
- Accelerator doubled in the German Keyboard menu made unique.

## beta 0.3.2 — 2026-12-06

- Count-in for the scores: Play gives a bar of metronome first (the loop's wood blocks, on the beats; 6/8 on the
  dotted quarters), "Count-in: 2 / 4" shown, the keys of the first notes already lit; the clicks are not recorded.
  A box to untick it, kept. / Décompte pour les partitions : Lire donne d'abord une mesure de métronome, les
  touches des premières notes déjà allumées ; les clics ne sont pas enregistrés. Une case pour l'enlever.
- Menu accelerators doubled in French, Spanish, Italian and Brazilian Portuguese made unique.

## beta 0.3.1 — 2026-12-06

- Import a whole folder: Scores > Import a folder... (File menu: Ctrl+Shift+I), or the folder dropped on the
  window. Every MIDI (.mid, .midi, karaoke .kar) or MusicXML file in it and its sub-folders, filed by genre when
  the folders are named like one (Rock, Metal, Pop, Variété, Electro, Rap, Film, Jeux vidéo, Classique...), the
  folder holding a file taken as its artist; the same file never twice; a summary at the end. Tens of thousands
  of pieces: the list stays quick (filters without reading the disk again, search once the typing pauses).
  / Importer tout un dossier : Partitions > Importer un dossier... (menu Fichier : Ctrl+Maj+I), ou le dossier
  déposé sur la fenêtre. Tous les fichiers MIDI ou MusicXML du dossier et de ses sous-dossiers, rangés par genre
  quand les dossiers en portent le nom, le dossier qui contient un fichier pris comme artiste ; jamais deux fois
  le même fichier ; un résumé à la fin.

## beta 0.3 — 2026-12-06

- Free libraries: Scores > Free libraries... receives a whole free library into your pieces: the Mutopia Project
  (hundreds of piano and harpsichord pieces in the public domain or under Creative Commons: Bach, Mozart,
  Beethoven, Chopin, Satie, folk tunes, hymns, ragtime...), credited to its source. Run it again later: only the
  new pieces come. / Bibliothèques libres : Partitions > Bibliothèques libres... reçoit toute une bibliothèque
  libre dans vos morceaux : le projet Mutopia (des centaines de morceaux pour piano et clavecin du domaine public
  ou sous Creative Commons), crédités à leur source. Relancé plus tard, seuls les nouveaux arrivent.
- Pieces sorted by genre (pop, rock, electro, jazz, classical, baroque, folk, Christmas...): a Genre filter, a
  search box, a level guessed for every piece that does not say it; right click on one of your pieces to file it
  in a genre. / Morceaux triés par genre : filtre Genre, recherche, niveau estimé pour chaque morceau qui ne le
  dit pas ; clic droit sur un de vos morceaux pour le ranger dans un genre.

## beta 0.2 — 2026-12-06

- Scores tab: 10 public-domain pieces arranged for Ritournelle, by level (Au clair de la lune, Frère Jacques, Ah !
  vous dirai-je maman, Ode à la joie, Jingle Bells, Douce nuit, Lettre à Élise, Greensleeves, Canon de Pachelbel,
  Prélude en do de Bach), played with the sound of the keys or silently, shown as a score (treble and bass
  staves, play head that the score follows) or as notes falling onto a keyboard; the keys to play light up on
  the MiniLab drawn too. Tempo from 25 to 200 %, click on the score to start from there. / Onglet Partitions :
  10 morceaux du domaine public arrangés pour Ritournelle, par niveau, joués avec le son du clavier ou en
  silence, affichés en partition (portées de sol et de fa, barre de lecture que la partition suit) ou en notes
  qui tombent sur un clavier ; les touches à jouer s'allument aussi sur le MiniLab dessiné. Tempo de 25 à
  200 %, clic sur la partition pour partir de là.
- Your own pieces: Import a piece (Ctrl+I) or drop a MIDI (.mid) or MusicXML (.musicxml, .mxl) file on the
  window; it is kept in Ritournelle's own folder, updates included. / Vos propres morceaux : Importer un
  morceau (Ctrl+I) ou déposer un fichier MIDI (.mid) ou MusicXML (.musicxml, .mxl) sur la fenêtre ; il est
  gardé dans le dossier de Ritournelle, mises à jour comprises.
- Drum kits on the keys: in the "Drum kits on the keys" family, one drum per key (kick on the lowest C), named on
  the keys drawn; recorded in the loop like any sound. / Kits de batterie sur les touches : une percussion par
  touche (grosse caisse sur le do le plus grave), nommée sur le clavier dessiné ; enregistrés dans la boucle
  comme n'importe quel son.
- Cut a slip at the start or the end of a layer: drag the yellow bars of the selected block, or right click >
  Cut the start up to here / Cut the end from here; nothing is deleted (Undo the cut). / Couper un loupé au
  début ou à la fin d'une couche : glisser les barres jaunes du bloc sélectionné, ou clic droit > Couper le
  début jusqu'ici / Couper la fin à partir d'ici ; rien n'est effacé (Annuler la découpe).
- Keyboard menu: show the names of the notes on the keys (Do Ré Mi in French), and the same loudness for every
  key (velocity off) for beginners. / Menu Clavier : afficher le nom des notes sur les touches, et même force
  pour toutes les touches (vélocité coupée) pour les débutants.
- Projects are .rit files (the .ritournelle ones still open); the loop can be exported as a standard MIDI file
  for any music software. / Les projets sont des fichiers .rit (les .ritournelle s'ouvrent toujours) ; la boucle
  s'exporte en fichier MIDI standard pour tout logiciel de musique.

## beta 0.1 — 2026-12-06

- Ritournelle 80s: 20 synthesizer sounds of the 1980s, in the new "80s synths" family after the General MIDI
  ones: Brass Synth, Poly Synth, Juno Pad, String Machine, Sweep Pad, Vox Pad, Warm Pad, Saw / Square / Pulse /
  Soft Lead, Synth Pluck, Analog / Acid / Square / Fat Bass, FM E.Piano, FM Bass, FM Bells, FM Mallet. Computed
  by Ritournelle when it is built (analog waves through filters and envelopes, detuned layers, FM): no
  recording of anyone's instrument, free like the rest. / Ritournelle 80s : 20 sons de synthés des années 80,
  dans la nouvelle famille « Synthés années 80 » après celles du General MIDI. Calculés par Ritournelle à sa
  compilation (ondes analogiques à travers filtres et enveloppes, couches désaccordées, FM) : aucun
  enregistrement de l'instrument de quelqu'un, libres comme le reste.
- Sound controls on knobs 3 to 8, on every sound: brightness, resonance, attack, release, wah speed, wah depth;
  also as dials in the window, with Reset. Recorded in the loop: each layer starts with the controls it was
  recorded with. / Réglages du son sur les encodeurs 3 à 8, sur tous les sons : brillance, résonance, attaque,
  relâchement, vitesse et profondeur du wah ; aussi en boutons dans la fenêtre, avec Réinitialiser. Enregistrés
  dans la boucle : chaque couche commence avec les réglages de son enregistrement.
- Projects: what you were doing comes back when Ritournelle starts again, even after switching the computer
  off (kept 2 s after each change). File > Save the project (Ctrl+S) / Open a project (Ctrl+O) / New project
  for .ritournelle files. / Projets : ce que vous faisiez revient au lancement suivant, même après avoir éteint
  l'ordinateur (gardé 2 s après chaque changement). Fichier > Sauvegarder le projet (Ctrl+S) / Ouvrir un projet
  (Ctrl+O) / Nouveau projet pour les fichiers .ritournelle.
- A loop made on a sound output at another rate is converted instead of playing at the wrong speed. / Une boucle
  faite sur une sortie son à une autre fréquence est convertie au lieu de jouer à la mauvaise vitesse.

## alpha 0.09 — 2026-12-06

- Export: the progress window no longer comes back after the file is written (it stayed at 99 % over the
  "Saved" window, and Cancel brought it back: Ritournelle had to be closed by force). / Export : la fenêtre de
  progression ne revient plus une fois le fichier écrit (elle restait à 99 % par-dessus la fenêtre
  « Enregistré », et Annuler la faisait revenir : il fallait fermer Ritournelle de force).

## alpha 0.08 — 2026-12-06

- Each layer keeps the volume and pan of the keys (knobs 1 and 2) it was recorded with, instead of playing at
  full volume; right click on a track > Volume and pan... to change them afterwards. / Chaque couche garde le
  volume et le panoramique du clavier (encodeurs 1 et 2) avec lesquels elle a été enregistrée, au lieu de jouer
  à plein volume ; clic droit sur une piste > Volume et panoramique... pour les changer ensuite.
- Blocks: a layer can be placed several times along the loop. Ctrl+C / Ctrl+V copies the selected block and
  pastes it right after; right click > Duplicate this block... asks how many copies. Drag a block to move it:
  it snaps to a bar (to the length of the first recording for a free loop); gaps are allowed and the loop lasts
  until the end of the last block. Delete removes the selected block. Double click mutes a layer. / Blocs : une
  couche peut être placée plusieurs fois dans la boucle. Ctrl+C / Ctrl+V copie le bloc sélectionné et le colle
  juste après ; clic droit > Dupliquer ce bloc... demande combien de copies. Glissez un bloc pour le déplacer :
  il se cale sur une mesure (sur la longueur du premier enregistrement pour une boucle libre) ; les blancs sont
  permis et la boucle dure jusqu'à la fin du dernier bloc. Suppr enlève le bloc sélectionné. Double clic : couper
  une couche.
- The drawing of the MiniLab is smaller by default (the border can still be moved, and is remembered), and it
  shows the pad bank chosen with Shift + Pad 2 at once, in its colours. / Le dessin du MiniLab est plus petit par
  défaut (la séparation reste déplaçable, et retenue), et il montre tout de suite la banque de pads choisie avec
  Shift + Pad 2, dans ses couleurs.

## alpha 0.07 — 2026-12-06

- Recording to a file: Record (button, or File menu, Ctrl+R) takes everything you play — keys, pads, loop, sound
  changes, levels — until you click again; Export the recording (Ctrl+E) writes it as FLAC, Ogg Opus or MP3. /
  Enregistrement dans un fichier : Enregistrer (bouton, ou menu Fichier, Ctrl+R) prend tout ce que vous jouez —
  clavier, pads, boucle, changements de son, niveaux — jusqu'au clic suivant ; Exporter l'enregistrement (Ctrl+E)
  l'écrit en FLAC, Ogg Opus ou MP3.
- FLAC 24 bits / 48 kHz by default; 16 or 24 bits, from 44.1 to 192 kHz. Ogg Opus about 260 kbit/s (48 kHz),
  MP3 320 kbit/s (44.1 or 48 kHz). The sound is computed again for the file at its own rate, not captured from the
  sound card: no crackle, even when the computer is busy; 16 bits is dithered. The choices are kept. / FLAC 24 bits
  / 48 kHz par défaut ; 16 ou 24 bits, de 44,1 à 192 kHz. Ogg Opus environ 260 kbit/s (48 kHz), MP3 320 kbit/s
  (44,1 ou 48 kHz). Le son est recalculé pour le fichier à sa propre fréquence, pas capté sur la carte son : aucun
  craquement, même si l'ordinateur est occupé ; le 16 bits est tramé (dither). Les choix sont retenus.
- Export the loop: played as many times as you want; once, it loops without a gap (the echoes of the end are at
  the start). / Exporter la boucle : jouée autant de fois que voulu ; une seule fois, elle boucle sans blanc (les
  échos de la fin sont au début).
- Files go to Music/Ritournelle by default, named with the date; "Show in folder" at the end. / Les fichiers vont
  dans Musique/Ritournelle par défaut, nommés avec la date ; « Afficher dans le dossier » à la fin.

## alpha 0.06 — 2026-12-06

- Pads of bank B (Shift + Pad 2): one pad per layer of the loop, lit in the colour of its track. An empty pad
  records a layer (and starts the loop when there is none), pressed again it keeps it; a short press on a layer
  mutes or brings it back (or plays when stopped), held 1.5 s it removes it. Recording pads blink red (orange
  during the count-in). / Pads de la banque B (Shift + Pad 2) : un pad par couche de la boucle, éclairé de la
  couleur de sa piste. Un pad vide enregistre une couche (et démarre la boucle s'il n'y en a pas), appuyé à
  nouveau il la garde ; un appui court sur une couche la coupe ou la rétablit (ou relance la lecture à l'arrêt),
  maintenu 1,5 s il l'efface. Les pads en enregistrement clignotent en rouge (orange pendant le décompte).
- Bank A stays the drums. / La banque A reste la batterie.

## alpha 0.05 — 2026-12-06

- Loops free or in bars: choose the tempo (or tap it: Shift + Pad 8) and 1, 2, 4 or 8 bars; Rec gives a bar of
  count-in, then records and closes the loop by itself at the end of the last bar. Metronome (wood blocks) on
  every beat, can be turned off. / Boucles libres ou en mesures : tempo (ou tap tempo : Shift + Pad 8) et 1, 2, 4
  ou 8 mesures ; Rec donne une mesure de décompte, puis enregistre et referme la boucle toute seule à la fin de
  la dernière mesure. Métronome (wood blocks) sur chaque temps, désactivable.
- Tracks: one coloured band per layer with the instrument's name, its notes, the beats and bars, and the play
  head; click to mute or hear a layer, right click to remove it. / Pistes : une bande colorée par couche avec le
  nom de l'instrument, ses notes, les temps et les mesures, et la barre de lecture ; clic pour couper ou
  entendre une couche, clic droit pour l'effacer.
- Stereo output meter in dB with peak hold. / Vumètre stéreo de sortie en dB avec mémoire de crête.
- The loop and the drawing of the MiniLab share the window with a movable border. / La boucle et le dessin du
  MiniLab se partagent la fenêtre, séparation déplaçable.

## alpha 0.04 — 2026-12-06

- Download page for everyone: https://ritournelle.arden-hifi.fr/ (README, Help menu, About, installer).
  / Page de téléchargement pour tous : https://ritournelle.arden-hifi.fr/ (README, menu Aide, À propos, installateur).
- Author credited: Luigi LAPLACE (About, Windows file properties, installer, macOS application).
  / Auteur crédité : Luigi LAPLACE (À propos, propriétés du fichier Windows, installateur, application macOS).

## alpha 0.03 — 2026-12-06

The loop. / La boucle.

- Shift + Pad 7 (Rec) arms the loop, the first note starts it, Rec (or Play) closes it; it then plays over and
  over. / Shift + Pad 7 (Rec) arme la boucle, la première note la démarre, Rec (ou Lire) la referme ; elle tourne
  ensuite en continu.
- Each Rec while it plays records a new layer over it, with the sound chosen at that moment: drums, bass,
  chords... up to 8 layers. / Chaque Rec pendant la lecture enregistre une nouvelle couche par-dessus, avec le son
  choisi à ce moment-là : batterie, basse, accords… jusqu'à 8 couches.
- Shift + Pad 6 plays or stops, Shift + Pad 4 undoes the layer being recorded or the last one; each layer can be
  muted from the window; keys R, Space and Ctrl+Z too. / Shift + Pad 6 lit ou arrête, Shift + Pad 4 annule la
  couche en cours ou la dernière ; chaque couche se coupe depuis la fenêtre ; touches R, Espace et Ctrl+Z aussi.
- Every note replayed on its exact sample, placed where it was heard (the output's latency is taken into
  account). / Chaque note rejouée à l'échantillon près, placée là où elle a été entendue (latence de sortie
  compensée).
- The help line reminds that notes repeating by themselves come from the MiniLab's arpeggiator (Shift + Pad 1).
  / La ligne d'aide rappelle que des notes qui se répètent seules viennent de l'arpégiateur du MiniLab.

## alpha 0.02 — 2026-12-06

First sounds. / Premiers sons.

- Plug in the MiniLab 3 and play: 274 sounds and 13 drum kits (GeneralUser GS, free), through the computer's
  default sound output. / Branchez le MiniLab 3 et jouez : 274 sons et 13 kits de batterie (GeneralUser GS,
  libre), sur la sortie son par défaut de l'ordinateur.
- Main encoder: turn to change the sound, press for the next family; the name on the MiniLab's display.
  / Encodeur principal : tourner pour changer de son, appuyer pour la famille suivante ; le nom sur l'écran.
- Pads: drums. Faders: volume, reverb, chorus, drums. Knobs 1 and 2: volume and pan of the keys. Touch strips
  and sustain pedal. / Pads : batterie. Faders : volume, réverbération, chorus, batterie. Encodeurs 1 et 2 :
  volume et panoramique du clavier. Bandes tactiles et pédale de sustain.
- Sound panel in the window: every sound by family, drum kit, levels, state of the sound output; the choices
  are kept for the next session. / Panneau des sons : tous les sons par famille, kit de batterie, niveaux, état
  de la sortie son ; les choix sont gardés pour la prochaine fois.
- MIDI diagnostic window: a line per second on the sound output (system, latency, rendering times).
  / Diagnostic MIDI : une ligne par seconde sur la sortie son (système, latence, temps de calcul).
- The keyboard: pad bank (A/B) and User program recognised, firmware version in the right order (1.1.1.78).
  / Le clavier : banque de pads (A/B) et programme User reconnus, version du firmware dans le bon ordre.

## alpha 0.01 — 2026-12-05

First version: the foundations. / Première version : les fondations.

- MiniLab 3 found automatically on Windows, Linux and macOS, followed when it is plugged in or out.
  / MiniLab 3 détecté automatiquement, suivi au branchement et au débranchement.
- The MiniLab drawn live: knobs, faders, pads, keys, touch strips, sustain pedal, main encoder.
  / Le MiniLab dessiné en direct : boutons, faders, pads, touches, bandes tactiles, pédale, encodeur.
- Its display and pad lights driven by Ritournelle (DAW mode: Shift + Pad 3); a message when the keyboard is
  in another mode. / Son écran et ses pads pilotés par Ritournelle ; message si le clavier n'est pas en mode DAW.
- MIDI diagnostic window (every message, saved to a text file). / Fenêtre de diagnostic MIDI.
- 9 languages: English, Français, Deutsch, Español, Italiano, Português (Brasil), Русский, 简体中文, 日本語.
- Automatic updates from GitHub. / Mises à jour automatiques depuis GitHub.
