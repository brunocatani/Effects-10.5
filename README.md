# Effects 10.5

Effects 10.5 is a native Fallout 4 VR rendering plugin that runs the supported parts of Fallout 4 ENB presets without the ENBSeries binary. It uses Microsoft Effects11 to compile the preset shaders, maps Fallout 4 VR's stereo color, depth, lighting, weather, and camera data, and renders the result separately for both eyes.

It is not a complete reimplementation of ENBSeries. Presets can look different from flat Fallout 4 when they depend on ENB features that Effects 10.5 does not yet provide.

## Requirements and preset installation

- Fallout 4 VR `1.2.72.0`.
- F4SEVR `0.6.21`.
- One compatible Fallout 4 ENB preset. Do not install an ENB binary.

Install the preset through MO2 with this structure:

```text
F4SE\Plugins\ENBliterator\ENB\
├── enbseries.ini
└── enbseries\
    ├── enbeffect.fx
    └── ...
```

The preset can also be inside one named directory, such as `ENB\REACTOR\`. Effects 10.5 searches only this location and loads exactly one valid preset at game startup. If it finds none or more than one, it loads no preset and explains the problem in the log. Restart the game after replacing a preset.

Runtime options are in:

```text
Documents\My Games\Fallout4VR\ENBliterator.ini
```

## Feature status

| Feature | Status |
| --- | --- |
| ENB post-processing | Working. Supports the preset prepass, bloom, lens, adaptation, main effect, postpass, palettes, and multiple-weather settings. |
| Stereo rendering | Working. Supported effects use separate eye resources and stereo-safe composition. |
| SSAO and SSIL | Working. The result can be subtle and depends heavily on the preset. |
| Detailed/contact shadows | Working. Intended as small contact detail rather than large replacement shadows. |
| Skylighting | Working. Strength and appearance depend on the preset and scene. |
| Complex parallax | Working for supported landscape materials with height data in the expected texture channel. It is not general object parallax. |
| Screen-space and puddle reflections | Partially working. They remain limited to visible screen data and can affect unsuitable materials in some scenes. |
| Native FO4VR visual corrections | Available as separate switches: native SAO, focus shadows, world far plane, precipitation occlusion, image-space modifiers, native screen-space reflections, lens flare, and sunbeams. FO4VR mislabels the native SSR gate as screen-space subsurface scattering. |
| Native SSLR replacement | Working and enabled by default. The coordinated fix covers eye-isolated blur, per-eye ray tracing, retained world radiance, and the surface-anchored cubemap composite. |
| Water world reflections | Experimental and disabled by default. Eye matching, camera stability, and distant environment capture are not final. |
| Depth of field | Not implemented. VR depth of field is intentionally outside the current scope. |

Effects that require full ENB engine hooks are not currently supported. This includes complete object/material shader replacement, particle lighting, ENB rain, full water and caustics replacement, volumetric fog or ray modification, procedural sun, and equivalent off-screen world-reflection systems.

## Performance

Effects 10.5 performs real rendering work for both eyes, so it can have a significant GPU cost. The largest costs are usually the preset's full-screen shader chain, SSAO/SSIL, screen-space reflections, and complex parallax. Cost increases with headset resolution, render scale, preset complexity, and enabled quality options.

Safe stereo-reuse optimizations for SSAO, contact shadows, and skylighting are enabled by default. Foveated reflections are optional because they reduce reflection work near the lens edges at a small quality cost. Complex parallax quality `0`, `1`, and `2` controls its ray-marching cost; higher quality can be expensive on blended landscape materials.

For performance testing, disable one feature at a time in `ENBliterator.ini`. Disabled rendering paths use dormant fast paths, but native visual corrections have their own independent switches.

## Troubleshooting

The runtime log is:

```text
Documents\My Games\Fallout4VR\F4SE\ENBliterator.log
```

Check it first for preset discovery, shader compilation, unsupported resources, and runtime initialization failures.
