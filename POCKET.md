# Warpline Pocket by ZTM : Warpline pour la MPC Sample sous Melodee

Warpline Pocket 1.7.0 (nom affiché : *Warpline Pocket by ZTM*) ajoute un **écran et une navigation faits pour la MPC Sample** (écran 320 × 218, gros encodeur,
K1 K2 K3) quand il tourne sous **Melodee**. Le moteur sonore, les 660 patchs, l'arpégiateur, GRAINZ, la matrice de
modulation, les états sauvegardés (uid `CvVm`, ordre des paramètres) sont **inchangés** : un projet enregistré avec la
1.5 se recharge à l'identique. Dans un hôte qui ne gère pas les écrans de plug-in (MPC Live / X, MPC standalone,
DAW), rien ne change : le plug-in garde son skin tactile.

Licence : GPLv3, comme Warpline. Le texte est affiché avec DejaVu Sans Condensed (licence libre Bitstream Vera) et
`stb_truetype` (domaine public), tous deux embarqués.

---

## Version 1.8 (remplace ci-dessous ce qui concerne les touches − et +)

**Commandes** : « − / + » = octave des pads (−3 à +3, appliquée par le plug-in sur sa page, car Melodee ne la change pas
à cet endroit). Retour : **ERASE**, ou tourner à gauche du premier élément jusqu'à « < BACK » puis pousser.
**SHIFT + ERASE** = accueil.

**CPU** : chaque patch est allégé au chargement s'il dépasse le budget (`src/PatchAdapter.h`, modèle ajusté sur
mesures x86) ; un régulateur baisse la limite de voix (jusqu'à 3) quand le temps de calcul approche l'échéance ;
les nombres dénormaux sont mis à zéro ; un écrêteur doux protège la sortie. **Non mesuré sur MPC Sample.**

**Patchs** : `.vital` et banques `.vitalbank` / `.vitallib` / `.zip` à poser dans `Warpline/Patches` à la racine de la
carte (lus à l'ouverture du plug-in). Sauvegarde : MENU > SYSTEM > SAVE PATCH (vers `Warpline/Patches/User`). L'arpégiateur
et GRAINZ ne font pas partie du format `.vital` et ne sont pas enregistrés dans le fichier.

**Bibliothèque** : `tools/adapt_library.cpp` allège les patchs d'usine pendant le build. `tools/make_instruments.py` a
produit 100 instruments synthétisés (non échantillonnés).

## 1. Ce que le SDK et Melodee permettent réellement (vérifié)

Sources lues : `sample-plugin-sdk` 0.2.0 (`include/sample_screen.h`, `docs/screens.md`, `docs/hosting.md`) et le code
de Melodee (`keremimo/melodee-sample`, `src/melodee/shell/plugin_jobs.cpp`, `plugin/screen_source.h`,
`plugin/plugin_screen.h`, `plugin/vst2_instance.cpp`). Les identifiants du SDK sont reconnus par Melodee depuis la
**0.11.0** (changelog), donc par la 0.17.0.

| Question | Réponse | Preuve |
|---|---|---|
| Le plug-in reçoit-il la **rotation** de l'encodeur ? | **Oui** (`SAMPLE_SCREEN_WHEEL`, crans, sens horaire positif) | `sample_screen.h`, tableau « Inputs » |
| … et sa **pression** ? | **Oui** (`SAMPLE_SCREEN_PUSH`, au relâchement). Une pression **longue** ouvre le menu de Melodee. | idem |
| **SHIFT + pression** ? | **Non.** L'état de SHIFT est lisible (champ `shift`), mais « the encoder held, and SHIFT + push, stay the host's ». | `docs/screens.md`, `docs/hosting.md` (« Keep the encoder held and SHIFT + push for the host ») |
| Existe-t-il une touche « Back » pour les plug-ins ? | **Non.** Melodee a une touche interne `ScreenKey::Back`, mais elle sert aux modules de ses propres appareils ; pour les plug-ins VST2/CLAP elle est « unused » et n'est appelée que depuis le code Move. | `screen_source.h` (« Back and Knob, which no plug-in of those formats takes »), `move_jobs_rest.cpp:193` |
| Affectations **dynamiques** de K1/K2/K3 ? | **Oui.** `controls()` est rappelée après chaque entrée et chaque dessin ; elle renvoie les 3 paramètres à tourner. | `sample_screen.h`, `plugin_jobs.cpp` |
| Curseur et arborescence **propres** ? | **Oui.** `draw()` et `input()` sont entièrement au plug-in ; Melodee ne dessine rien par-dessus sauf B1–B3, ses menus et notices. | `docs/screens.md` « Where it shows » |
| **Synchronisation** physique / graphique ? | **Oui.** `redraw()` demande un dessin (n'importe quel thread) ; chaque image donne `shift`, `pots[3]`, `pots_live[3]`, `playing`, `time_ms`. | `sample_screen.h` |
| **Soft takeover** ? | **Fait par Melodee** (reprise de valeur, comme pour tout paramètre). Le plug-in affiche seulement où se trouve le potentiomètre (`pots`) tant qu'il n'a pas rattrapé la valeur (`pots_live` = 0). | `docs/screens.md` « K1-K3 and pickup » |

### Limites du SDK, et solutions retenues

1. **SHIFT + PUSH ne peut pas être « BACK »** : Melodee le garde (il sort de la page du plug-in). **Solution** :
   **« − » = BACK**, **SHIFT + « − » = HOME** (retour à l'écran principal), **« + » = ENTRER** (comme la pression).
   Ce sont des touches imprimées de la MPC Sample, livrées au plug-in par `SAMPLE_SCREEN_STEP`. L'indication
   `- BACK` est affichée en haut à droite (`- HOME` quand SHIFT est tenu), à la place de `SHIFT + PUSH`.
   Sur l'écran principal, « − » ne fait rien. Si l'utilisateur appuie quand même sur SHIFT + PUSH, c'est Melodee qui
   quitte la page PANEL (comportement de l'hôte, hors de portée du plug-in).
2. **Pression longue** = menu de Melodee (PRESETS, TRANSPORT, etc.) : non interceptable, et c'est utile.
3. **Dessin** : chaque appel doit prendre moins de 2 ms ; couleur RGB565 ; au plus une demande de dessin toutes les ~30 ms. Warpline ne redessine que si
   l'image change (comparaison avec la précédente) et ne demande des images que quand une valeur affichée bouge.
4. **MUTE / ERASE** gardent les fonctions de Melodee (le plug-in ne les réclame pas).
5. **Réglage** : *Settings > SCREEN > Plug-in screens* doit être sur ON . Sur une piste
   PLUGIN, l'écran est sur **B1 › PANEL** (la première page de B1, avant PRESETS et EDIT). **EDIT** reste la liste de
   paramètres de Melodee.
6. Aucune API de Melodee 0.17.0 n'est utilisée en dehors du SDK public : pas de modification de Melodee.

---

## 2. L'écran : page principale et pages graphiques (1.7)

La page principale reprend l'écran *MAIN* de la MPC Live, réduit à 320 × 218 :

```
WARPLINE  [ patch : type + nom ]            <- pousser : liste des patchs
POCKET by ZTM
[ARP][GRAINZ][ MOD ][ MENU ]                <- ARP / GRAINZ : pages ; MOD : matrice ; MENU : tout le reste
[OSC 1][OSC 2][OSC 3][FILTER 1]             <- chacun avec sa miniature (table d'onde, courbe de filtre)
[ENV1][ENV2][ENV3][  MACROS  ]              <- enveloppes en miniature, 4 petits potards
 K1 .. 0.00   K2 .. 0.00   K3 .. 0.00       <- toujours : nom, valeur, barre des 3 potentiomètres
```

Tourner l'encodeur promène le cadre blanc d'une fenêtre à l'autre (de gauche à droite, de haut en bas) ; K1-K3 suivent
la fenêtre sous le cadre. **Pousser** ouvre la page de la fenêtre, illustrée comme sur la Live :

| Page | Image | Potards (4) | Pastilles |
|---|---|---|---|
| OSC 1 / 2 / 3 | table d'onde en relief : la trame jouée en couleur, les autres en gris (lue dans le moteur) | WT POS, UNISON, DETUNE, LEVEL | table, mode de distorsion, MORE |
| FILTER 1 | courbe de réponse calculée (coupure, résonance, blend) | CUTOFF, RESO, DRIVE, BLEND | modèle, style, MORE |
| ENV 1 AMP / 2 / 3 | enveloppe A-D-S-R avec ses points | ATTACK, DECAY, SUSTAIN, RELEASE | MORE |
| MACROS | 4 potards (noms donnés par le patch) | MACRO 1-4 | Eco/High MODE, nombre de voix |
| ARP, GRAINZ | potards | Rate/Gate/Octaves/Swing, Size/Density/Position/Mix | marche, mode, MORE |

Dans une page : l'encodeur déplace le cadre blanc entre les pastilles et les potards ; **pousser** sur un potard ouvre la
fenêtre de réglage fin (tourner = fin, SHIFT = grossier, pousser = valider) ; sur une pastille, la liste de choix ou la
bascule ; **MORE** ouvre le menu complet du module (transpose, morph, keytrack, mix, filtre 2, etc.). Un module a quatre
potards mais la MPC Sample a trois K : **K1-K3 prennent trois des quatre**, les trois premiers, ou les trois derniers
quand le cadre est sur le quatrième ; les étiquettes K1/K2/K3 sous les potards montrent toujours lesquels sont liés.
**« − »** revient d'un niveau, avec le cadre là où vous l'aviez laissé.

Les menus de la section 3 (liste) restent accessibles par **MENU** ou **MORE** : ils couvrent tous les paramètres.

## 2b. Commandes

| Commande | Action |
|---|---|
| **Tourner l'encodeur** | déplace le cadre blanc ; **SHIFT + tourner** : 5 crans d'un coup (dans les listes) |
| **Pousser l'encodeur** | entre dans un module, ouvre une liste, bascule un interrupteur, valide |
| **« − »** | **retour** au niveau précédent (universel) ; **SHIFT + « − »** : retour à l'écran principal |
| **« + »** | comme pousser l'encodeur |
| **K1 K2 K3** | toujours actifs : ils règlent les 3 paramètres du groupe sous le cadre blanc |

* **Sur un groupe** (ligne « OSC 1 › WAVETABLE » par exemple) : K1/K2/K3 = ses trois paramètres. Pousser l'ouvre en
  trois colonnes ; le cadre blanc choisit un paramètre, pousser le modifie (voir plus bas).
* **Sur un module** (OSC 1, FILTER, EFFECTS…) : le cadre l'entoure ; pousser ouvre son sous-menu ; K1-K3 restent sur
  le premier groupe du module, pour ne jamais être « vides ».
* **Sur un paramètre seul** : interrupteur = bascule ; choix de 3 valeurs ou moins = fait défiler ; plus long
  (table d'onde, modèle de filtre, source/destination de modulation…) = **liste** (cadre blanc, ● = valeur actuelle,
  pousser = valider) ; nombre = **réglage fin** à l'encodeur (SHIFT = grossier). K1 prend alors ce paramètre.
* **Patchs** : liste de 660 patchs, **SHIFT + tourner** change le filtre de type (ALL, Arp, Bass, …), pousser charge.
  K1-K3 = Macro 1-3 pendant la navigation.

Le bandeau du bas affiche toujours **K1 K2 K3 : nom, valeur, barre**. Si un potentiomètre n'a pas encore rattrapé la
valeur (après un changement de groupe), un **repère blanc** indique sa position sur la barre jusqu'à ce qu'il la
rejoigne : aucune valeur ne saute.

### Contexte restauré au retour
Chaque niveau garde sa position de curseur, son défilement et son groupe : « − » rend exactement l'écran quitté,
avec les mêmes affectations K1-K3. Profondeur d'arbre illimitée (pile dynamique).

---

## 3. Arborescence

```
WARPLINE
├─ PATCHES                     liste filtrable (type), macros sur K1-K3
├─ OSCILLATORS
│  ├─ OSC 1 / 2 / 3
│  │   ├─ WAVETABLE   Position · Warp · Level
│  │   ├─ UNISON      Detune · Unison · Morph
│  │   ├─ PITCH       Transpose · Fine · On
│  │   ├─ TABLE       liste des tables (Basic Shapes … + vos WAV)
│  │   ├─ WARP MODE   liste des modes de distorsion spectrale
│  │   └─ POWER
│  ├─ MIX  ·  ON / OFF  ·  NOISE / SAMPLE
├─ FILTER   FILTER 1 / 2 (Cutoff·Reso·Drive, Blend·Keytrack·Mix, Model, Style, Power) · VOICE
├─ ENVELOPES  AMP, ENV 2, ENV 3 (A·D·S et Release), MACROS
├─ MODULATION  MOD MATRIX (16 slots : Source · Dest · Amount) · LFOS 1-4 · GEN 1/2
├─ EFFECTS     DISTORTION · DELAY · REVERB · CHORUS · PHASER · GRAINZ
├─ PERFORM     ARPEGGIATOR · CHORD
└─ SYSTEM      Volume/Voices/Unison · Quality · Engine Thread
```

Les cinq niveaux de l'exemple du cahier des charges sont couverts : *écran principal › Oscillators › OSC 1 ›
WAVETABLE (groupe) › Position/Warp/Level (réglage)*, et *OSC 1 › TABLE (liste)*. Seuls les paramètres que Warpline
expose réellement sont proposés (pas de « Phase » ni de mode de lecture, qui n'existent pas dans le plug-in ; le
« Morphing » est `Morph`, et l'importation de wavetable se fait comme avant en déposant des WAV dans
`<lecteur>/Warpline/Wavetables`, puis en redémarrant : ils apparaissent dans la liste TABLE ; le sélecteur de carte SD
tactile de la 1.5 n'existe pas sans écran tactile).

### Ajouter un menu
Tout est dans `tree()` de `src/PocketUI.h`. Exemple : un nouveau groupe dans OSC 1 :
`group("MON GROUPE", couleur, { "id_param_1", "id_param_2", "id_param_3" }, { "Nom 1", "Nom 2", "Nom 3" })`.
Les identifiants sont les `id` des paramètres de `Warpline.cpp` (`v_osc_1_level`, `arp_on`, …). Un identifiant
inconnu est simplement ignoré ; pour les contrôler : `WARPLINE_POCKET_CHECK=1` au lancement de la prévisualisation
(§5) affiche ceux qui manquent.

---

## 4. Compiler sur GitHub et installer

### Compiler
1. Copiez les fichiers de ce paquet dans votre dépôt (même arborescence), puis *commit* et *push*.
2. Onglet **Actions › MPC Sample (Melodee) › Run workflow** (ou un *push* sur `main`, ou une étiquette `v1.6.0` qui
   crée aussi une *Release* avec le zip).
3. Quand la tâche est verte, ouvrez-la et téléchargez l'artefact **Warpline-mpc-sample** : un zip
   `Warpline-1.6.0-mpc-sample.zip` (environ 240 Mo, à cause des 660 patchs).

La tâche installe le compilateur croisé `zig` 0.13.0 (celui du SDK d'inMusic), compile pour **aarch64, glibc 2.31,
cortex-a55** (`tools/build_mpc_sample.sh`), vérifie que seul `VSTPluginMain` est exporté et que la glibc requise est
≤ 2.31, puis empaquette le dossier `CLVRKE - VST - Warpline` (plugin.json, `VST/warpline-arm64.so`, `Content/`).
Elle tente aussi la bibliothèque 32 bits (anciennes MPC) ; si elle échoue, le paquet n'a que la 64 bits.
En local : `pip install ziglang==0.13.0 && bash tools/build_mpc_sample.sh`.

### Installer
* Copiez le zip dans `Melodee/Plugins` sur la carte : Melodee le décompresse au prochain affichage du sélecteur ;
* ou, MPC branchée en USB-C : ouvrez `http://melodee.local`, déposez le zip sur **Plug-ins**, **Install**.

Ensuite : piste **PLUGIN › Warpline**, puis **B1 › PANEL**.

---

## 5. Ce qui a été testé, et ce qui ne l'a pas été

**Testé ici (Linux x86-64) :**
* Warpline complet compilé avec la nouvelle entrée ; les **455 paramètres** sont lus, **0 identifiant manquant** dans
  l'arborescence (`WARPLINE_POCKET_CHECK=1`).
* L'écran piloté par l'outil `sample-preview` du SDK, la même interface d'appel que Melodee : navigation sur plusieurs
  niveaux, retour avec restauration du curseur et du défilement, listes de choix, réglage fin, interrupteurs, filtre
  de type et chargement d'un patch (« AR 2-Step Arp » chargé, macros liées), SHIFT + « − » vers l'accueil, K1-K3
  réaffectés à chaque déplacement du cadre. Les captures sont reproductibles : `bash tools/pocket_preview.sh`
  (ou la tâche optionnelle *preview* du workflow).
* La bibliothèque **aarch64** se compile avec le même `zig` / glibc 2.31 que le SDK d'inMusic ; seul
  `VSTPluginMain` est exporté ; glibc requise : 2.30.

**Non testé (pas de matériel) : à vérifier sur la MPC Sample :**
* le fonctionnement sur Melodee 0.17.0 réelle : sens de rotation, fluidité, lisibilité de la police à
  bout de bras, reprise des potentiomètres (repère blanc) ;
* la charge CPU : le **son n'a pas été modifié**. Pour économiser du CPU sur la MPC Sample, les réglages de Warpline
  restent *Quality = Eco*, *Max Voices*, *Max Unison*, *Engine Thread* (menu **SYSTEM**), et le filtre CPU des patchs.
  Je n'ai aucune mesure sur le matériel : « adaptation audio » = compilation native aarch64 cortex-a55, pas de
  nouvelle optimisation.

Si un point cloche sur la machine, le plus utile est : la version de Melodee, la page où l'écran s'affiche, et une
photo de l'écran.
