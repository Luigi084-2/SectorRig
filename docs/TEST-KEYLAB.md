# Tester SectorRig avec un KeyLab Essential mk3, un KeyLab mk3 ou une MiniLab 37

Pour une MiniLab 37 : mettez-la en mode DAW (Shift + le pad Prog) avant de commencer ; à l'étape 10, utilisez la
banque de pads « Transport ».

Ce test sert à vérifier ce que le clavier envoie vraiment, commande par commande, pour que SectorRig le prenne en
charge précisément. Il dure environ 15 minutes. Il suffit de suivre les étapes dans l'ordre et d'envoyer le
fichier obtenu à la fin, avec quelques notes sur ce que vous avez vu.

## Avant de commencer

1. Installez SectorRig beta 0.5 ou plus récente : <https://github.com/Luigi084-2/SectorRig/releases>.
2. Fermez tous les autres logiciels de musique : Analog Lab, Arturia MIDI Control Center, votre logiciel de
   musique (DAW), etc. Ils bloquent le clavier.
3. Branchez le KeyLab en USB, puis lancez SectorRig.
4. **À noter :** ce qu'affiche la ligne d'état en haut de la fenêtre (elle devrait dire par exemple « KeyLab Essential 49 mk3
   connecté ») et ce qu'affiche l'écran du KeyLab.

## Le relevé

1. Ouvrez le menu **Clavier > Diagnostic MIDI...** (ou Ctrl+D).
2. Cochez **Tous les ports du clavier**, puis cliquez sur **Effacer**, puis sur **Demander au clavier qui il est**.
3. Pour chaque étape ci-dessous, cliquez d'abord sur le bouton **Repère** (son numéro avance tout seul), puis
   faites les gestes de l'étape, lentement, une commande après l'autre.

| Repère | Ce qu'il faut faire |
|---|---|
| 1 | Jouer le do le plus grave, le do du milieu, puis le do le plus aigu. Puis appuyer fort sur une touche et la garder enfoncée 2 secondes en appuyant plus fort. |
| 2 | Molette de pitch : en haut, en bas, relâcher. Molette de modulation : de bas en haut puis en bas. Pédale de sustain, si vous en avez une : appuyer, relâcher. |
| 3 | Boutons d'octave : une fois vers le bas puis jouer une touche, deux fois vers le haut puis jouer une touche, puis revenir au milieu. |
| 4 | Tous les pads, un par un (8 sur le KeyLab Essential, 12 sur le KeyLab mk3). Puis appuyer sur le pad 1 et le garder 2 secondes en appuyant plus fort. |
| 5 | (KeyLab Essential seulement) Changer de banque de pads (passer aux pads 9 à 16), puis pads 1 à 8 de nouveau, un par un, puis revenir à la première banque. |
| 6 | Potentiomètres 1 à 9, un par un : chacun du minimum au maximum (sur le KeyLab mk3, qui n'a pas de butée : deux tours à gauche puis deux tours à droite). |
| 7 | Faders 1 à 9, un par un : chacun de tout en bas à tout en haut. |
| 8 | Grand encodeur : 3 crans vers la droite, 3 crans vers la gauche, puis l'enfoncer une fois. |
| 9 | Les boutons sous l'écran (4 sur le KeyLab Essential, 8 sur le KeyLab mk3), de gauche à droite, rangée du haut puis rangée du bas. |
| 10 | Les boutons de transport, un par un, dans l'ordre où ils sont sur le clavier, de gauche à droite. |
| 11 | Les boutons Back (s'il y en a un), Save, Quantize, Undo, Redo, Metro (métronome), Tap, un par un. |
| 12 | Tous les autres boutons restants (Shift, Chord, Scale, Arp, Bank, Part, Prog...), un par un, **en notant sur un papier l'ordre dans lequel vous les avez pressés**. |
| 13 | Choisir un autre programme sur le KeyLab (avec son bouton de programme), jouer deux touches, puis cliquer sur **Reconnecter** dans SectorRig et jouer de nouveau deux touches. |

4. Cliquez sur **Enregistrer...** : un fichier `sectorrig-midi-....txt` est proposé dans Téléchargements.

## À envoyer

- Le fichier `sectorrig-midi-....txt`.
- La liste des boutons de l'étape 12, dans l'ordre.
- Ce que vous avez vu, même brièvement :
  - l'écran du KeyLab : montre-t-il le nom du son quand vous tournez le grand encodeur ?
  - les pads : sont-ils allumés en couleurs ? et après le changement de banque ?
  - un son a-t-il été joué par un bouton ou un pad qui n'aurait pas dû en faire ?
  - le dessin du clavier dans SectorRig a-t-il suivi vos gestes ?

## Depuis la beta 0.7 : les voyants et les boutons sous l'écran

Sans diagnostic, juste en regardant le clavier :

- **Voyants** : Play allumé en vert pendant que la boucle tourne, Record en rouge pendant l'enregistrement, Metro qui
  clignote au tempo quand une boucle en mesures joue avec le métronome ; Undo et Redo allumés faiblement quand il y a
  une couche à annuler ou à rétablir. Les voyants des boutons sous l'écran : faiblement allumés.
- **Boutons sous l'écran** : l'écran montre-t-il au-dessus d'eux `<FAM`, `FAM>`, `<KIT`, `KIT>` (et `VELO` sur le
  KeyLab mk3, rangée du bas) ? Les deux premiers changent de famille de sons, les deux suivants de kit de batterie.
  Les libellés restent-ils affichés après avoir tourné le grand encodeur ? Sont-ils coupés ?
- **Quantize** : enregistrer une couche un peu en décalé, appuyer sur Quantize (les notes se calent), encore une fois
  (elles reviennent comme jouées). **Undo** puis **Redo** : la couche part puis revient.
