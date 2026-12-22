# Translating SectorRig / Traduire SectorRig

*[Français plus bas](#français).*

Every text of SectorRig is in one file per language: `translations/sectorrig_<language>.ts`
(the Qt Linguist format, also read by [Weblate](https://weblate.org)). SectorRig reads these files directly:
no tool to run, a corrected file is used as it is.

Languages today: `fr` Français, `de` Deutsch, `es` Español, `it` Italiano, `pt_BR` Português (Brasil),
`ru` Русский, `zh_CN` 简体中文, `ja` 日本語 (English is the language of the code).
The first translations were written for the first version: **native speakers, please review them**.

## Correct a translation

1. Open `translations/sectorrig_<language>.ts` in [Qt Linguist](https://doc.qt.io/qt-6/linguist-translators.html)
   or in any text editor (it is XML: `<source>` is the English text, `<translation>` yours).
2. Keep `%1`, `%2`... (replaced by numbers or names), the tags such as `<b>` or `<br>`, and one `&` in menu
   names (the letter after it is the keyboard shortcut; Chinese and Japanese write it as `(&F)` at the end).
3. Send the file in an [issue](https://github.com/Luigi084-2/SectorRig/issues) or a pull request.

`python3 tools/i18n/ts_tool.py check` says how much of each language is translated and refuses a translation
that lost a `%1` or a tag.

## Texts shown on the keyboard's display

The MiniLab 3 display shows Latin letters only (ASCII). SectorRig writes accents without them (é -> e) and
Cyrillic in Latin letters (Пэд -> Ped). When a translation cannot be written in Latin letters (Chinese, Japanese),
the display shows the English text. Keep these texts short (about 16 characters): *Ready to play, Pad %1,
Velocity %1, Knob %1, Fader %1, Play, Stop, Record, Loop, Tap tempo, Sound library: soon*.

## Add a language

1. `python3 tools/i18n/ts_tool.py new <code>` (for example `nl`, `pl`, `ko`, `zh_TW`, `ar`) creates the file.
2. Add one line in `src/core/Languages.cpp` (the code and the name of the language in itself) and one in
   `src/resources/resources.qrc`.
3. Translate, then open a pull request (or send the file: we will do steps 1 and 2).

For developers: a new text in the code is written `tr("English text")` in a class with `Q_OBJECT` named like its
file; `python3 tools/i18n/ts_tool.py update` adds it (empty) to every language. The build fails when a `.ts`
file is not in step with the code.

---

## Français

Tous les textes de SectorRig sont dans un fichier par langue : `translations/sectorrig_<langue>.ts`
(format Qt Linguist, lu aussi par Weblate). SectorRig lit ces fichiers directement : un fichier corrigé est
utilisé tel quel.

**Corriger une traduction** : ouvrez le fichier dans Qt Linguist ou un éditeur de texte (`<source>` = anglais,
`<translation>` = votre texte), gardez `%1`, `%2`..., les balises `<b>`, `<br>` et un seul `&` dans les menus,
puis envoyez le fichier dans une *issue* ou une *pull request*. Les premières traductions ont été écrites pour
la première version : **relecture par des locuteurs natifs bienvenue**.

**Écran du clavier** : il n'affiche que des lettres latines ; les accents sont retirés, le cyrillique écrit en
lettres latines, et le chinois ou le japonais remplacés par le texte anglais. Gardez ces textes courts
(environ 16 caractères).

**Ajouter une langue** : `python3 tools/i18n/ts_tool.py new <code>`, une ligne dans `src/core/Languages.cpp`
et une dans `src/resources/resources.qrc`, puis traduire.
