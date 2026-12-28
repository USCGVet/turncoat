# Movements, hands, guns and gun sounds

How the soldiers' movements, the player's arms, the seven guns and their sounds were made, and how to change them. Everything here is our own work:
nothing is traced from or taken out of another game, and nothing is measured from one except the few general figures named under "Gun sounds". It needs
Python 3 with numpy, scipy and Pillow, and Blender 5.2. The folder `work` is any empty folder outside of the repository. All commands run from the root
of the repository.

## Guns: `tools/own_guns`

Each gun is one Python file that says in millimetres what it is made of (`assault.py`, `support.py`, `antitank.py`, `medic.py`, `sniper.py`, `pistol.py`,
`launcher.py`). `kit.py` has the parts, `paint.py` the colours, wear and dirt, `marks.py` the lettering.

```
python tools/own_guns/marks.py pistol
blender -b --factory-startup -P tools/own_guns/make.py -- pistol work 4096
python tools/own_guns/files.py pistol work assets/models/weapons 1024
```

The last number is the size of the pictures: 1024 for the pistol, 2048 for the others. If a gun changes where a hand holds it, lay the hands on again.

## Hands: `tools/own_hands`

The arms start as a person from MPFB2 (CC0), a Blender add-on. Sleeve and glove are sewn on and painted by rule. How the hands lie on each gun is worked out
finger by finger against the surface of the gun, and written into `assets/animations/own_hands.txt`.

```
blender -b -P tools/own_hands/arm_from_human.py -- tools/own_hands/arm_raw.npz
cd tools/own_hands
python cloth.py sleeve 2048
python cloth.py glove 2048
python holds.py ../.. pistol          (for every gun; draws pictures too, with the program that BLENDER names)
python arms_make.py ../.. .
```

`python search.py ../.. pistol:front` tries many ways to lay a hand on and keeps the best one in `best.json`. The table at the top of `arms_make.py` says
where each gun has its muzzle, its magazine, its bolt and the port that throws out the shells.

## Gun sounds: `tools/own_gun_sounds`

Every shot is calculated: a pressure wave, a deep thump, the body of the boom, burning gas, the clicks of the bolt, and then the bullet that leaves as a
falling rush of air. No recording goes in. The longer the barrel, the lower and longer the sound.

```
python tools/own_gun_sounds/gun_sounds.py
```

This writes four variations for every gun into `assets/audio/own`. The game finds sounds by their file name, so a new `wep_m4a1_fire.wav` (and `_1`, `_2`,
`_3`) is the new shot of the M4A1 without a rebuild. The table `GUNS` at the top of the script has the barrels, the whiz of the bullets and how long the
sounds last. The sounds are dry: the game adds the echo of the surroundings.

As a guide to what a loud rifle is like, a few rifles of Battlefield 3 were measured in general terms: how loud they are from moment to moment, how the
pitches are balanced, how fast the hiss fades and roughly when the bolt clicks, averaged and rounded. The basic numbers of the script were tuned towards
those averages, the rest was set by listening. No sound, waveform or file of that game is in the script or in the sounds.

## Movements: `tools/soldier_moves`

The takes come from NVIDIA Kimodo (`Kimodo-SOMA-RP-v1.2`), which makes movements from a sentence and a path. `jobs.json` has the sentences, paths and seeds.
`build.py` picks the best takes, puts them onto the skeleton of the soldiers, keeps the feet on the ground, closes the loops and writes
`assets/animations/soldier_moves.tcmove`. The first two commands need Kimodo's own Python, and the takes need about 500 MB.

```
python tools/soldier_moves/gen_server.py work
python tools/soldier_moves/neutral.py work/neutral.npz
python tools/soldier_moves/build.py work assets/animations/soldier_clips.tcanim assets/animations/soldier_moves.tcmove
```

`gen_server.py` waits for more jobs when it is done. An empty file `work/jobs/stop` ends it.

## In the game

Shells and flashes have no files. `src/render/tc_gunfire.cpp` throws the shells and shapes the flames, `src/render/tc_flash_hlsl.h` draws every flash
from its number, so that no two look alike.
