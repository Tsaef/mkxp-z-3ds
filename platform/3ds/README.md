# mkxp-z-3ds

Port expérimental de mkxp-z (RGSS : RPG Maker XP / VX / VX Ace) sur Nintendo 3DS.
Cible : **New 3DS** uniquement (CPU 804 MHz, plus de RAM).

## Build

Le build se fait dans GitHub Actions (`.github/workflows/3ds.yml`) avec l'image
`devkitpro/devkitarm`. Chaque push sur la branche `3ds` produit un `.3dsx` en artefact.

En local :

```sh
docker run --rm -v "$PWD":/src -w /src devkitpro/devkitarm make -C platform/3ds
```

Copier `mkxp-z-3ds.3dsx` dans `sd:/3ds/` et le lancer depuis le Homebrew Launcher.
Le jeu à tester va dans `sd:/3ds/mkxp-z-3ds/game/` (au minimum `Game.ini` et `Data/`).

SDL2 est compilé depuis les sources (`scripts/build-sdl2.sh`) : devkitPro ne fournit que SDL 1.2.

## Tester en une commande (3dslink)

`tools/3ds-test.py` télécharge le dernier build CI, l'envoie à la 3DS, la lance et
affiche le journal en direct (aussi enregistré dans `tools/logs/`).

1. Une fois : installer [GitHub CLI](https://cli.github.com) et faire `gh auth login`.
2. Sur la 3DS : ouvrir le Homebrew Launcher et appuyer sur **Y** (netloader).
3. Sur le PC : `python platform/3ds/tools/3ds-test.py --push-log`

`--push-log` publie le journal sur la branche `3ds-logs` (lisible par Claude).
Options : `--ip` (si la 3DS n'est pas détectée), `--file mkxp-z-3ds.3dsx` (appli de
test), `--local chemin.3dsx`. Windows : autoriser Python dans le pare-feu (port 17491).

## Feuille de route

| Jalon | Objectif | État |
|---|---|---|
| 0 | Toolchain + CI, `.3dsx` qui démarre et affiche les infos console | fait (à tester sur console) |
| 1 | Cross-compilation de Ruby (MRI 3.1) pour ARM11, `puts` depuis Ruby | validé sur New 3DS |
| 2 | SDL2 3DS + zlib : lire et décompresser `Data/Scripts.rxdata` depuis la SD | validé (Pokémon Z : 262 scripts, 259 compilés en 9,3 s) |
| 3a | Premier rendu citro2d : PNG du jeu → texture PICA200 (tuiles Morton), mise à l'échelle, alpha | validé (Pokémon Z) |
| A | Vrai mkxp-z (Ruby 1.8.7) sur 3DS, rendu et son neutres | validé : Pokémon Z atteint sa boucle principale |
| B | Couche GL -> citro3d (`port/gl3ds.cpp`) : textures, FBO, shaders -> TEV | à faire |
| 4 | Effets (ton, teinte, transitions) via combineurs TEV ou CPU | à faire |
| 5 | Audio (OGG/WAV/MIDI), entrées, mise à l'échelle 640×480 → 400×240 | à faire |
| 6 | Premier petit jeu RMXP jouable, puis Pokémon Essentials | à faire |

## Architecture du port de mkxp-z

mkxp-z appelle OpenGL ES 2.0 via une table de fonctions remplie par
`SDL_GL_GetProcAddress` (`src/display/gl/gl-fun.cpp`). Plutôt que de réécrire tout le
rendu (Bitmap, Sprite, Tilemap, Window...), on garde le code de mkxp-z tel quel et on
fournit ces fonctions GL nous-mêmes dans `port/gl3ds.cpp`, au-dessus de citro3d :

- textures GL -> `C3D_Tex` (tailles arrondies à une puissance de 2 ; les shaders de
  mkxp-z utilisent `texSizeInv`, donc les coordonnées s'adaptent seules) ;
- framebuffers -> `C3D_RenderTarget` sur texture ;
- shaders GLSL identifiés par leur source (`mkxp_shader_*`) -> shaders de sommets PICA
  + combineurs TEV.

Autres remplacements dans `port/` : `main3ds.cpp` (pas de fenêtre, un seul thread),
`eventthread3ds.cpp` (touches 3DS -> manette SDL), `audio3ds.cpp` (muet pour l'instant),
shims `pixman.h`, `uchardet.h`, `theoraplay.h`, en-têtes OpenAL.

Jeu attendu dans `sd:/3ds/mkxp-z-3ds/game/` (dossier complet : `Game.ini`, `Data/`,
`Graphics/`, `Fonts/`...). Rapport d'erreur dans `sd:/3ds/mkxp-z-3ds/log.txt`.

## Ruby sur 3DS

`scripts/build-ruby.sh` cross-compile Ruby 3.1.3 en `libruby-static.a` (mis en cache en CI).
Adaptations :

- `ruby-3ds/ruby_3ds_compat.h` : inclus de force dans Ruby (prototypes manquants).
- `ruby-3ds/include/sys/mman.h` + `ruby_3ds_compat.c` : `mmap` anonyme via `memalign`
  (piles des Fibers), stubs POSIX (uid, pipe, exec, signaux...).
- `patches/ruby/0001-gc-no-read-barrier-on-3ds.patch` : pas de barrière de lecture
  pour `GC.compact` (pas de signaux ni de `mprotect`). **Ne pas appeler `GC.compact`.**
- Pas d'extensions natives ni d'encodages non intégrés pour l'instant.

## Contraintes connues

- **Threads Ruby** : `Thread.new` + `join` bloque sur console. libctru crée les pthreads
  en priorité 0x3F sur le cœur 0, et le noyau 3DS ne fait pas de préemption : le thread
  principal (plus prioritaire) ne cède jamais la main. Pas de pipe pour le timer thread
  non plus. Sans impact tant qu'un seul thread Ruby tourne (cas de mkxp-z).

- Le PICA200 n'a pas de fragment shaders programmables : les 34 shaders GLSL de
  `shader/` doivent être réécrits en combineurs TEV ou calculés sur le CPU.
- `miniffi` (Win32API) est désactivé sur 3DS.
- Ruby : pas de `fork`, threads limités ; extensions natives à compiler statiquement.
