# Sandbox sample project

The editor opens this project by default. Files you drag onto the editor window, or pick with **Import...**, are copied into `assets/` (into whichever folder the Content Browser is showing).

```
assets/
  textures/   images (.png, .jpg, .ktx2)
  models/     models (.gltf, .glb)
  audio/      sounds (.wav, .mp3, .flac, .ogg)
  scripts/    gameplay scripts (.cs, from milestone 8)
  scenes/     scenes (.scene.json): main is the startup scene, components shows
              parenting, per-axis scale, tiling and sprites, models an imported model
```

Each asset has a `.meta` file next to it with its ID and import settings. Commit those too, and move or delete them together with the file (the editor does that for you). Imported versions go to `.cache/`, which git ignores.

The rocket and the chime are made by `tools/make_sandbox_assets.py`.

Open another project with `AdventureEditor --project path/to/MyGame`.
