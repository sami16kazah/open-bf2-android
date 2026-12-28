# Recast, the parts used here

[Recast](https://github.com/recastnavigation/recastnavigation) v1.6.0 (commit 6dc1667f580357e8a2154c28b7867bea7e8ad3a7) by
Mikko Mononen and contributors, zlib licence (`License.txt`). The copy was taken from
[Ryan1490's OpenBF2 fork](https://github.com/Ryan1490/OpenBF2), with the two changes made there, both marked in the source:

- `addSpan` (`RecastRasterization.cpp`): where two surfaces merge, the one with the higher top decides what the ground is.
- `rcBuildContours` (`RecastContour.cpp`): the lists of a contour set start empty, so a failure can be cleaned up.

Left out because nothing here uses them: `RecastLayers.cpp` and `RecastMeshDetail.cpp`, and the other libraries (Detour,
DetourCrowd, ...). The heights inside a polygon come from `NavBuilder.cpp`.
