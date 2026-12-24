# Publier une nouvelle version de SectorRig

Même fonctionnement que VLCAD. Les versions sont compilées et publiées par GitHub Actions
(`.github/workflows/build.yml`). SectorRig installé chez les utilisateurs vérifie la dernière version publiée
(`https://api.github.com/repos/Luigi084-2/SectorRig/releases/latest`) et propose la mise à jour.

## À chaque version

**Règle : toute évolution poussée sur `main` avec un nouveau numéro de version devient une mise à jour**
proposée à tous ceux qui ont SectorRig installé. Aucune étiquette à créer à la main.

1. Numéro de version dans `CMakeLists.txt`, **les deux lignes du haut** (c'est le seul endroit : l'icône Windows,
   l'application macOS et l'installateur le reprennent).
   Convention : `alpha 0.02` = version `0.0.2` = étiquette git **`v0.0.2`** (créée automatiquement) ; depuis la
   bêta : `beta 0.1` = version `0.1.0` = **`v0.1.0`**, puis `beta 0.1.1` = `0.1.1`, `beta 0.2` = `0.2.0`.
2. Section `## alpha 0.02 — date` en tête de `CHANGELOG.md` : elle devient le texte de la version sur GitHub
   et dans la fenêtre « Mise à jour disponible ».
3. Si des textes de l'interface ont changé : `python3 tools/i18n/ts_tool.py update` (sinon les tests échouent).
   Et les liens de téléchargement du `README.md` (nom de la version, en anglais et en français) : le test `readme` échoue
   s'ils sont restés à la version d'avant.
4. Envoyer le code : `git add -A`, `git commit -m "alpha 0.02"`, `git push`.
5. GitHub Actions voit que la version `v0.0.2` n'existe pas encore : il compile Windows, Linux et macOS, lance
   tous les tests et l'auto-test des paquets, puis crée l'étiquette `v0.0.2` sur ce commit et publie la version
   avec `SectorRig-Setup-alpha-0.02.exe`, le zip portable, `SectorRig-alpha-0.02-x86_64.AppImage` et
   `SectorRig-0.0.2-macos-universal.dmg`. La publication n'attend pas macOS : le .dmg est ajouté à la
   version quand il est prêt (les machines macOS de GitHub se font parfois attendre des heures). Dès que la version Intel
   est compilée, `SectorRig-0.0.2-macos-intel.dmg` est publiée seule (un Mac Apple Silicon la lance avec Rosetta 2) ;
   l'universelle prend sa place quand elle arrive.
   Suivi : onglet **Actions** du dépôt. Si un test échoue, rien n'est publié.

Un push **sans changement de numéro** ne fait que compiler et tester sous Linux : les utilisateurs ne voient rien.

**Exception : la version `0.0.0` (base du fork) n'est jamais publiée**, elle est seulement compilée et testée.
La première version publiée est `beta 0.1` = `0.1.0`.

## Durées

- Première compilation Windows et macOS : environ une heure (vcpkg compile Qt), mise en cache ensuite.
  Le cache est refait si `vcpkg.json` ou le commit vcpkg (`VCPKG_COMMIT` dans `build.yml`) changent.
- Linux (AppImage, compilée sur Ubuntu 24.04 : fonctionne sur les distributions de 2024 et plus récentes) : quelques minutes.
- Entretien des caches : workflow « Caches vcpkg (entretien) », chaque lundi (GitHub efface un cache inutilisé
  depuis 7 jours).

## Essayer sans publier

Onglet **Actions** > « SectorRig » > **Run workflow** : installateur, AppImage et dmg en artefacts
téléchargeables, sans créer de version.

## Points d'attention

- Ne jamais réutiliser un numéro déjà publié.
- Une version marquée « pre-release » sur GitHub n'est pas proposée en mise à jour.
- Windows : l'installateur parle la langue de Windows quand Inno Setup l'a (français, anglais, allemand,
  espagnol, italien, portugais du Brésil, russe, japonais ; chinois : anglais).
- macOS : application universelle (arm64 + x86_64 fusionnés), macOS 14.4 minimum, signature ad hoc seulement
  (pas de compte développeur Apple) : première ouverture par Réglages Système > Confidentialité et sécurité >
  « Ouvrir quand même ».
- Les Mac Intel de GitHub (`macos-15-intel`) restent disponibles jusqu'au retrait de l'image macOS 15.
