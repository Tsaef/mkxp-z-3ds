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

## Feuille de route

| Jalon | Objectif | État |
|---|---|---|
| 0 | Toolchain + CI, `.3dsx` qui démarre et affiche les infos console | en cours |
| 1 | Cross-compilation de Ruby (MRI 3.1) pour ARM11, `puts` depuis Ruby | à faire |
| 2 | SDL2 3DS + PhysFS : lecture des fichiers d'un jeu sur la SD | à faire |
| 3 | Backend de rendu citro3d (sprites, bitmaps, tilemap) à la place d'OpenGL | à faire |
| 4 | Effets (ton, teinte, transitions) via combineurs TEV ou CPU | à faire |
| 5 | Audio (OGG/WAV/MIDI), entrées, mise à l'échelle 640×480 → 400×240 | à faire |
| 6 | Premier petit jeu RMXP jouable, puis Pokémon Essentials | à faire |

## Contraintes connues

- Le PICA200 n'a pas de fragment shaders programmables : les 34 shaders GLSL de
  `shader/` doivent être réécrits en combineurs TEV ou calculés sur le CPU.
- `miniffi` (Win32API) est désactivé sur 3DS.
- Ruby : pas de `fork`, threads limités ; extensions natives à compiler statiquement.
