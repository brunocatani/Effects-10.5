# Effects 10.5

> **Very experimental:** Effects 10.5 hooks and replaces parts of the Fallout 4 VR rendering pipeline. It may produce broken visuals, fail to compile a preset, crash the game, or conflict with other graphics plugins. Keep a working mod profile available while testing.

Effects 10.5 is a native Fallout 4 VR plugin that runs supported parts of Fallout 4 ENB presets without ENBSeries. It uses Microsoft's Effects11 runtime to compile ENB `.fx` files and renders supported effects separately for both eyes.

Effects 10.5 is not a complete ENBSeries replacement. A preset can look different from flat Fallout 4 when it depends on ENB features, resources, or engine hooks that are not implemented.

**Effects 10.5 is a personal mod.** The author will not release it on Nexus Mods, so do not expect it there: what is in this repository is all that is provided. It has no packaged release and no support, and you build and use it at your own risk. You may use its code in your own mods. You may not release it, or bundle it into your own mod, mod list or pack, without the author's explicit permission. See [License](#license).

## Requirements

- Fallout 4 VR `1.2.72.0`.
- F4SEVR `0.6.21`.
- One Fallout 4 ENB preset.
- No ENBSeries DLL, `enbhost.exe`, `d3d11.dll`, or `dxgi.dll`.

## Installing a custom ENB preset

Install the preset through MO2 so the virtual game Data directory contains exactly one of these layouts.

Direct layout:

```text
Data\
└── F4SE\Plugins\effects_10.5\ENB\
    ├── enbseries.ini
    ├── enbpalette.bmp             optional
    └── enbseries\
        ├── enbeffect.fx
        ├── enbbloom.fx            optional
        ├── enblens.fx             optional
        ├── Include\               keep preset includes here
        └── ...
```

Named preset layout:

```text
Data\F4SE\Plugins\effects_10.5\ENB\My Preset\
├── enbseries.ini
└── enbseries\
    └── ...
```

Rules for custom presets:

- The preset root must contain both `enbseries.ini` and an `enbseries` directory.
- Keep the preset's original relative paths. Custom includes, LUTs, palettes, and textures must stay where its `.fx` files expect them.
- Leave exactly one valid preset under `ENB`. Backup copies that also contain `enbseries.ini` and `enbseries` are detected as additional presets and stop loading.
- Restart Fallout 4 VR after adding, removing, or replacing a preset. Preset selection and shader compilation occur at startup.
- Do not copy the ENBSeries binaries supplied by an ENB preset. Effects 10.5 loads the preset files itself.
- Shader compilation errors and missing resources are written to the Effects 10.5 log. A preset that uses unsupported ENB functions may require adaptation before it can compile or render correctly.

## Configuration

Effects 10.5 creates its runtime configuration on first launch:

```text
Documents\My Games\Fallout4VR\Mods_Config\effects_10.5\effects_10.5.ini
```

The INI controls the custom effects, native visual corrections, stereo reuse, reflections, water reflections, and complex parallax. Most values support hot reload; replacing the ENB preset still requires restarting the game.

## Feature status

| Feature | Current status |
| --- | --- |
| ENB post processing | Supports the preset prepass, bloom, lens, adaptation, main effect, postpass, palettes, custom textures, and multiple weather settings. Preset compatibility varies. |
| Stereo rendering | Supported effects use separate eye resources and stereo composition. Runtime testing is still required for each preset and feature combination. |
| SSAO and SSIL | Implemented. Appearance and GPU cost depend on the preset. |
| Detailed and contact shadows | Implemented as local contact detail. |
| Skylighting | Implemented. It depends on qualified scene lighting and depth inputs. |
| Complex parallax | Implemented for qualified landscape and supported mesh material shaders with compatible height data. |
| Screen space and puddle reflections | Implemented but still experimental. They are limited by visible screen data and material qualification. |
| Native FO4VR fixes | Includes native SAO, focus shadows, far plane, precipitation occlusion, image space modifiers, stable native screen space reflections, cubemap correction, lens flare, and sunbeams. |
| Water reflections | Close and far water paths are implemented, including shared world radiance. This remains experimental. |
| Depth of field | Not implemented because conventional screen space depth of field is unsuitable for VR. |

Full object and material shader replacement, particle lighting, ENB rain, complete water and caustics replacement, volumetric fog or ray replacement, and procedural sun are not fully implemented.

## Performance

Effects 10.5 performs full screen rendering for both eyes. The most expensive parts are usually the preset shader chain, SSAO and SSIL, reflections, and complex parallax. Cost rises with headset resolution, render scale, preset complexity, and quality settings.

For A/B testing, change one feature at a time in `effects_10.5.ini`. Foveated reflections and lower parallax quality can reduce GPU cost, but they change image quality.

## Troubleshooting

The runtime log is:

```text
Documents\My Games\Fallout4VR\F4SE\effects_10.5.log
```

Check it for preset discovery, duplicate presets, `.fx` compilation errors, missing textures or includes, rejected render resources, and initialization failures. Treat every new preset as unqualified until it has been tested in both eyes during head rotation and translation.

## Building from source

There is no packaged release. The build needs Visual Studio 2022, CMake 4.2 or newer, vcpkg with `VCPKG_ROOT` set, and a CommonLibF4VR checkout whose path is passed as `COMMON_LIB_F4VR_PATH`.

```powershell
cmake --preset fast -DCOMMON_LIB_F4VR_PATH=<path to CommonLibF4VR>
cmake --build build-fast --config Release
```

To copy the plugin into a mod folder after each build, also set `POST_BUILD_COPY_PLUGIN=ON` and `COPY_PLUGIN_BASE_PATH=<mod folder>`. The tests are outside the default build:

```powershell
cmake --build build-fast --config Release --target build_tests
ctest --test-dir build-fast -C Release --output-on-failure
```

## Credits

- **Microsoft and Chuck Walbourn** for [Effects 11 (FX11)](https://github.com/microsoft/FX11), the runtime that compiles and runs the preset's `.fx` files, and for DirectXTex.
- **doodlum and the Community Shaders contributors** for [Skyrim Community Shaders](https://github.com/community-shaders/skyrim-community-shaders), and **northaxosky and the contributors** of [FO4 Community Shaders](https://github.com/northaxosky/fallout4-community-shaders). Their open work on replacing and patching the engine's shaders is the reference this plugin learned from, and its DXBC container checksum follows theirs.
- **Boris Vorontsov** for [ENBSeries](http://enbdev.com), whose preset format and effect files this plugin reads.
- **Marty McFly (Pascal Gilcher)** and **AMD** for the depth of field and contrast adaptive sharpening shaders in the bundled test preset.
- The **F4SE team** and the **CommonLibF4 and CommonLibF4VR maintainers**.
- The authors of MinHook, spdlog, xbyak, rapidcsv and rsm-mmio.

## License

[Personal Mod License](LICENSE): the GNU GPL v3's terms with two added rules. In short:

- You may read, build, run and change Effects 10.5 for yourself.
- You may copy parts of its code into a different mod of your own. Those parts are then under the GNU GPL v3.
- You may not release Effects 10.5, a build of it or a renamed or repackaged version of it, on Nexus Mods or any other mod site, mod list, collection or pack, without the author's explicit permission.
- You may not bundle it into your own mod, mod list or pack without that permission. Name it as a requirement and link to this repository.

The license text decides; this summary does not replace it.

The ENB preset in `assets/NextGenLighting` is third-party work kept as a fixture for the build checks and tests. Its files stay under their own authors' terms, stated in their headers, and are not covered by this license.
