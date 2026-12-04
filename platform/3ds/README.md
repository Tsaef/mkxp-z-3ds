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

## Feuille de route

| Jalon | Objectif | État |
|---|---|---|
| 0 | Toolchain + CI, `.3dsx` qui démarre et affiche les infos console | fait (à tester sur console) |
| 1 | Cross-compilation de Ruby (MRI 3.1) pour ARM11, `puts` depuis Ruby | validé sur New 3DS |
| 2 | SDL2 3DS + zlib : lire et décompresser `Data/Scripts.rxdata` depuis la SD | validé (Pokémon Z : 262 scripts, 259 compilés en 9,3 s) |
| 3a | Premier rendu citro2d : PNG du jeu → texture PICA200 (tuiles Morton), mise à l'échelle, alpha | validé (Pokémon Z) |
| 3 | Backend de rendu citro3d (sprites, bitmaps, tilemap) à la place d'OpenGL | à faire |
| 4 | Effets (ton, teinte, transitions) via combineurs TEV ou CPU | à faire |
| 5 | Audio (OGG/WAV/MIDI), entrées, mise à l'échelle 640×480 → 400×240 | à faire |
| 6 | Premier petit jeu RMXP jouable, puis Pokémon Essentials | à faire |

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
