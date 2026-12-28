# Movements, hands and guns

How the soldiers' movements, the player's arms and the seven guns were made, and how to change them. Everything here is our own work: nothing is
measured from, traced from or taken out of another game. It needs Python 3 with numpy, scipy and Pillow, and Blender 5.2. The folder `work` is any
empty folder outside of the repository. All commands run from the root of the repository.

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
