# Complex Parallax Performance Optimization

## Current cost

ENBliterator's landscape complex parallax is correctness-first. Every active
landscape pixel traces one stereo-correct ray through the blended height field.
Each height evaluation currently samples the specular alpha of all four
landscape layers.

The current quality presets use these step ranges:

| `[COMPLEXPARALLAX] Quality` | Minimum steps | Maximum steps |
| --- | ---: | ---: |
| `0` | 8 | 12 |
| `1` | 12 | 20 |
| `2` | 16 | 28 |

The shader has a hard safety ceiling of 32 steps. At quality 1, the worst case
is approximately 88 height-texture samples per pixel: four initial samples,
up to 20 four-layer ray samples, and four samples used to refine the final
intersection. Quality 2 can reach approximately 120. This is in addition to
the normal landscape diffuse, normal, specular, and LOD samples, and FO4VR
renders the work independently for both eyes.

The height polarity conversion has negligible cost. The ray-marched,
four-layer height evaluation is the expensive part.

## Phase 1: lossless shader optimizations

These changes should preserve the current image and remain the first priority.

1. Cache the previous ray sample.
   The final intersection refinement currently resamples the previous UV,
   although that depth was already read by the preceding loop iteration. Keep
   the previous UV, layer depth, and sampled depth while marching. This removes
   four texture samples from every pixel that reaches the refinement step.

2. Skip exactly zero-weight layers.
   `BlendedDepth` samples all four textures even when one or more normalized
   landscape weights are exactly zero. Use explicit `SampleGrad` branches for
   active weights only. Because gradients are calculated before the branch,
   derivative behavior remains defined. Do not introduce an epsilon cutoff in
   the lossless path; skipping small non-zero weights would be a quality trade.

3. Add single-layer and two-layer fast paths.
   Most landscape pixels should not require four meaningful height layers.
   Specialized paths can reduce a ray step from four samples to one or two.
   The generic four-layer path remains the fallback and must produce the same
   blended depth.

4. Avoid square root work outside the fade transition.
   Compare squared eye distance against squared `fadeStart` and `fadeEnd`.
   Return immediately beyond `fadeEnd`, use full strength inside `fadeStart`,
   and calculate the actual distance only within the transition interval.

5. Preserve the existing early exits.
   Pixels with zero parallax depth or a completed distance/LOD fade must never
   enter the height loop. Build-enforced shader checks should protect these
   exits against regression.

## Phase 2: material and draw eligibility

The largest avoidable cost is executing complex parallax on landscape draws
that do not contain meaningful height data.

1. Establish an explicit height-capable material/texture contract.
   A texture merely having an alpha channel does not prove that alpha contains
   a parallax height map. Qualification must be deterministic and cached; it
   must not use GPU readback, filesystem I/O, or texture scans in a draw hook.

2. Bind the replacement shader only for qualified draws.
   Unqualified landscape draws should retain the exact stock pixel shader and
   pay no parallax constant-buffer or ray-marching cost.

3. Cache qualification by stable D3D11 resource identity.
   Resolve it when resources become known, invalidate it on device/resource
   recreation, and keep the render hot path to a bounded lookup.

This phase needs a verified source of texture/material identity before it is
implemented. Guessing from alpha format alone would create false positives and
visual corruption.

## Phase 3: controlled quality scaling

These options trade bounded detail for performance and must remain explicit.

1. Retain the current `Quality=0/1/2` tiers, but measure their actual GPU cost
   after Phase 1 rather than reducing the high-quality default blindly.

2. Make step count depend on projected displacement as well as grazing angle.
   When the maximum parallax shift is below a pixel, extra ray steps cannot
   produce visible detail. A conservative screen-space error bound can reduce
   distant work without visible popping.

3. Scale steps through the distance fade.
   The current displacement fades from 2048 to 8192 game units, but the loop
   retains its full step range until the effect reaches zero. Reducing steps as
   displacement approaches zero is a high-value optimization, provided the
   transition is continuous and tested in-headset.

4. Offer independently configurable fade distances and step limits only after
   safe clamping and hot reload are implemented. Invalid values must preserve
   the last valid runtime state.

5. A dominant-layer-only mode may be offered as an explicitly lower-quality
   option. It must never replace the full blended-height path at high quality.

## Phase 4: advanced acceleration

If profiling still shows unacceptable cost, investigate hierarchical or cone
step mapping. A min/max height hierarchy can skip empty ray intervals and
retain a refined final intersection, but it requires generated auxiliary
height data, additional texture memory, a material build pipeline, and robust
fallback behavior. It is a separate subsystem, not a small shader tweak.

Do not use a monoscopic result for both eyes, temporal reprojection from one eye
to the other, or half-resolution post-processing. Complex parallax changes the
material UV before G-buffer output; those shortcuts would break stereo surface
locking or move the effect to the wrong rendering stage.

## Measurement and acceptance

Optimization should be driven by non-blocking D3D11 timestamp/disjoint queries
around qualified parallax draws or by repeatable external GPU captures. Never
stall the render thread waiting for query results.

Record, for each quality level:

- GPU frame time with complex parallax off and on.
- Number of qualified parallax draws.
- Screen resolution and headset render scale.
- Exterior location, view direction, weather, and test save.
- Visual stability during head translation and rotation in both eyes.

The optimized implementation is acceptable only if:

- Rocks still protrude and cavities still recede.
- Parallax remains locked to the surface in both eyes during head movement.
- Layer transitions do not pop or change height polarity.
- Distance and LOD fades remain continuous.
- High quality preserves the current visual result.
- Lower tiers clearly document and isolate their quality tradeoffs.
- Feature-off rendering continues to use the stock shader path.

## Recommended implementation order

1. Add GPU timing and draw/sample-path counters.
2. Cache the previous sample.
3. Add exact zero-weight and active-layer fast paths.
4. Add squared-distance fade fast paths.
5. Measure all three existing quality levels in the same runtime scene.
6. Add projected-displacement and fade-aware step scaling if still needed.
7. Design deterministic height-material qualification.
8. Consider hierarchical height acceleration only if the measured result still
   misses the performance target.
