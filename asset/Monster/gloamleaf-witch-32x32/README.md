# Gloamleaf Witch

A top-down woodland witch with a bent charcoal hat, hanging charm, ivory hair, antique-gold cloak trim and a leaf-bearing staff. This pack contains 568 transparent 32 × 32 frames. Nine actions each have eight facings. The only locomotion cycle is a walk.

## Import

Use the fixed (16, 29) ground pivot on every tile, with pixel coordinates measured from the top left. Slice on a 32 × 32 grid with zero margin and spacing. Use point/nearest-neighbor texture filtering. All animation is in place, including the fall. Translate the game object when walking.

- frames/ contains individual numbered PNGs, starting at 01.
- strips/ contains a single row per action and direction.
- sheets/ contains one PNG per action. Read frames left to right. Rows are S, SE, E, NE, N, NW, W and SW.
- gloamleaf-witch.png and gloamleaf-witch.json form a packed atlas. The JSON lists pixel rectangles, per-frame durations in milliseconds, loop flags and optional frame events. A clip may continue on the next atlas row.
- layers/ contains matching sheets for the actions with effects. Stack rear-fx.png, character.png and front-fx.png in that order. Layers use the same origin and dimensions as the combined sheet. Empty effect cells are transparent. Visual effects are contained in the 32 × 32 tile.

## Clips

| Action | Frames per facing | Timing in ms | Playback | Cue (frame starts at 01) |
| --- | --- | --- | --- | --- |
| Idle | 6 | 220, 145, 160, 230, 85, 130 | Loop | — |
| Walk | 8 | 92, 79, 82, 87, 92, 79, 82, 87 | Loop | — |
| Branch strike | 8 | 105, 85, 61, 42, 58, 72, 84, 125 | One shot | contact on 05 |
| Hurt | 5 | 46, 90, 82, 94, 125 | One shot | — |
| Die | 9 | 85, 70, 85, 75, 60, 63, 94, 120, 300 | Hold final pose | down on 09 |
| Wildflower mend | 8 | 105, 95, 92, 115, 130, 122, 100, 150 | One shot | heal on 05 |
| Gilded thorn | 8 | 110, 90, 85, 65, 45, 70, 90, 140 | One shot | release on 05 |
| Gloam veil | 9 | 110, 95, 82, 80, 95, 160, 100, 85, 125 | One shot | ward_open on 06 |
| Starfall | 10 | 110, 105, 90, 110, 110, 65, 55, 80, 95, 145 | One shot | impact on 07 |

Wildflower mend brings two pale blossoms up around the character. Gilded thorn sends a gold dart in the facing direction. Gloam veil draws a lavender orbit in front of and behind the witch. Starfall drops a bright star onto a marked point. The cues identify moments for your own healing, hit or projectile logic.

## Preview and listing media

Open preview/index.html in a browser. The arrows or WASD walk, Space swings the staff, H heals and 1–3 cast Gilded thorn, Gloam veil and Starfall. X shows hurt and K plays death. The last death frame holds until R resets the preview or you select another action. Click a frame to inspect it. Grid and Zoom 2× change the view.

The itch/ folder contains the 630 × 500 cover, two banners, a forest still, and three GIFs. The scene uses the actual exported animation frames. Preview ground shadows are separate from the transparent sprites.
