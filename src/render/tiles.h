#ifndef TW_RENDER_TILES_H
#define TW_RENDER_TILES_H

#include <stdint.h>

#include "geom.h"
#include "platform.h"

#define TILE_W    8
#define TILE_H    8
/* SCREEN cells at scale 1. The WORLD is larger and lives in main.c: at
 * scale 2 the view is 40x30 cells of 16x16, which is a window onto it. */
#define SCREEN_COLS 80   /* 80 * 8 == 640, the panel exactly */
#define SCREEN_ROWS 60   /* 60 * 8 == 480 */

/* THERE IS NO RUNTIME ATLAS LOADER, deliberately. Keeping a dev-only viewer
 * alive past its purpose would have put a dev-only key in the middle of the
 * discoverability test, which is the thing being measured.
 *
 * tools/png2bin.py still generates assets/tiles.bin and the port still ships
 * it, because the launch script's GameDataFile presence check needs the file
 * to exist. Re-adding a loader is twenty lines when real art arrives. */

/* One tile, 1-bit, coloured at blit time: set bits take fg, clear
 * bits take bg. That is the whole blitter -- read a bit, write one of two
 * colours, no alpha and no blending.
 *
 * x0/y0 are PIXELS, not cells, and `scale` pixel-doubles the 8x8 glyph.
 *
 * Scaling rather than authoring 16x16 art is deliberate for the size test:
 * it holds the glyphs, the colours and the scene identical and changes ONLY
 * the size, so a better result cannot be claimed by three changes at once.
 * Real 16x16 art would use the extra detail and is a separate question.
 *
 * The format here is 8x8 1-bit, pixel-doubled, deliberately, so the elevation
 * and fog work is not three changes at once. Declined: native 16x16 art, still
 * 1-bit (four times the design surface at the same screen size, with the
 * loader removed and twenty lines to re-add); and more than 1-bit per tile,
 * which would allow interior shading and unpick "recolouring is free". */
void tiles_draw(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                uint32_t fg, uint32_t bg, int scale);

/* MEASUREMENT INSTRUMENT, NOT A RENDER PATH. Exists solely for --alphabench
 * (a benchmark): per-pixel source-over blend of
 * the glyph's two colours onto whatever the framebuffer holds, at constant
 * `alpha` 0..255. Every SHIPPED overlay stand-in is opaque by design --
 * stipple, badge, edge strips -- and the tint variants are colour transforms
 * computed before the blit. Nothing in the game calls this; the benchmark
 * decides whether anything ever may. */
void tiles_draw_blend(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                      uint32_t fg, uint32_t bg, int scale, unsigned alpha);

/* Foreground-only glyph blit: set bits draw, clear bits leave the
 * framebuffer alone. For glyph overlays on sprite cells. */
void tiles_draw_over(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                     uint32_t fg, int scale);

/* ---- 16x16 SPRITE ATLAS --------------------
 *
 * THE LOADER RE-ADDED, as the note above promised it would be when real art
 * arrived. Native 16x16 (no doubling), palettised to the master set
 * (index 31 is transparent, a pixel cannot hold an off-set colour),
 * extracted from the CC0 Kenney packs by tools/pack2bin.py, whose PICKS
 * table is the provenance of every cell
 * (assets/packs/PROVENANCE.md).
 *
 * The 32-colour master is not a design ceiling: the research figure it came
 * from is PER SPRITE, not per game. The table is 32 entries TODAY; the byte index allows 256 at no
 * per-tile cost. What binds is ~16 colours per sprite, separation between
 * colours the player must tell apart, and 6-8 rankable brightness steps.
 *
 * Absence is not an error: the artlab shows its real-art strip only when
 * the bin is present, and nothing else reads it yet. */
int  tiles_sprites_load(const char *path);   /* returns count, 0 on absence/garbage */
int  tiles_sprites_count(void);
/* Integer scale only -- screen cells are 32px, a clean 2x of the
 * 16x16 source. Non-integer scaling is what B (24px) lost on. */
void tiles_draw_sprite(fb_t *fb, int x0, int y0, int idx, int scale);

/* THE WET PALETTE (at 32px on real art): covered-but-remembered is a
 * blue-shift, and on a palettised atlas that is ONE 32-entry transform
 * computed once -- the zero-cost mechanism the benchmark demanded. Built by
 * the caller so the mix target and strength stay where the other harness
 * constants live. */
/* N WET PALETTES AT RISING STRENGTHS, NOT ONE.
 *
 * `wet` used to be a FLAG and the renderer could draw exactly two states. The
 * simulation now carries a moisture QUANTITY with several levels coexisting, so
 * a fade would have existed in the data and been INVISIBLE on the panel -- every
 * arithmetic assertion passing while the screen showed a two-tone strip.
 *
 * THE COUNT IS SET BY THE DEVICE, NOT BY THE SIMULATION, and they are different
 * numbers that look like the same number. Moisture holds NINE values (0..8).
 * `SPR_WET_LEVELS` is what this LCD can separate: 6-8 rankable brightness steps,
 * measured on our own panel, and
 * SIX is chosen inside that range rather than at its ceiling because ambient
 * light lifts blacks on a handheld and the top of a measured range is where a
 * step disappears first. */
#define SPR_WET_LEVELS 6u

/* THE WET, DAMP AND NIGHT TABLES ARE RAMPS NOW, NOT MIXES.
 * Tide bands are ramps, not tints; night is a lookup, not a filter.
 * tools/groundart.py builds, per palette slot, the slot each
 * colour becomes at each wet and damp level and its night colour at each
 * night level, and pack2bin writes them into sprite_ids.h (WET_IDX,
 * DAMP_IDX, NIGHT_RGB). Under water a colour goes onto the sea's ramp by its
 * lightness (wading keeps the bed's structure, deeper water flattens it);
 * damp sand goes onto the mud ramp; night steps each colour down its own
 * ramp and a little toward the sea. The older colours no wave has redrawn
 * yet keep the old damp darkening and night darken-and-desaturate. */
void tiles_sprites_ramps_build(void);

/* THE DAMP RAMP IS A DARKENING, NOT A BLUE SHIFT, AND IT
 * IS A SEPARATE PALETTE FAMILY FROM `wet`.
 *
 * THE REASON: damp ground that reaches the colour of water makes it impossible
 * to read where the water is, and blue paint over the ground is not what damp
 * ground looks like -- it looks like a darker version of itself and slowly
 * gets lighter.
 *
 * THE COLLISION FOLLOWED FROM THE BLUE. Damp and water were the SAME
 * transform at different strengths -- `tiles_sprites_wet_palette(toward=blue)`
 * -- so they converged toward one colour BY CONSTRUCTION. A darkening never
 * moves toward water's hue, so the collision cannot occur.
 *
 * RESEARCHED (documented, not measured): wet sand is darker because water's
 * refractive index is close to the grains', so light bends less at each
 * boundary, travels farther inside the sand and more of it is absorbed. It is a
 * REFLECTANCE LOSS. The ground keeps its own hue and loses brightness.
 *
 * `wet` STAYS BLUE AND THAT IS CORRECT: a pawn standing in water is seen
 * THROUGH water, which is a real blue shift. Two meanings, now two transforms
 * rather than two strengths of one. */

/* NIGHT, AS A THIRD DIMENSION ON THE SAME PALETTE TABLES.
 *
 * THE TECHNIQUE IS DOOM'S COLORMAP AND NOT AN ALPHA OVERLAY, and the reason
 * is arithmetic rather than taste: an overlay is a read-modify-write over
 * 640x480 = 307,200 pixels EVERY FRAME, on top of a ground path that is
 * currently a `memcpy` of pre-expanded rows. A precomputed ramp adds NOTHING
 * per pixel -- the palette a sprite is looked up in is chosen at the draw, and
 * night just chooses a different one.
 *
 * WE GET DOOM'S COST WITHOUT DOOM'S COLOUR DAMAGE. Doom's ramp had to land
 * back inside its own 256 indices, which is where the greenish shifts and the
 * flattened darks came from. Ours does not: the source art is palettised and
 * the OUTPUT tables are full `uint32_t`, so a night entry is a true darkened
 * RGB and is never re-quantised.
 *
 * A DARKENING PLUS A DESATURATION, AND NO BLUE SHIFT. That is not a style
 * choice either. Damp used to be a blue mix, and at some point the dampness
 * was the same colour as the water, which made it impossible to read where
 * the water was. A blue-shifting night walks straight back into that collision
 * with night ground, damp ground and shallow water all converging. The blue
 * stays with the sky and the sea.
 *
 * `SPR_NIGHT_LEVELS` is welded to the simulation's `SIM_NIGHT_STEPS` in
 * `draw_world.c`: the picture and the work rules must read the same number or
 * the game shows a night it is not simulating. */
#define SPR_NIGHT_LEVELS 4u

/* Build the night tables from the day ones. CALL ORDER IS LOAD-BEARING and it
 * is the same order `tiles_sprites_look_variants` already needs: variants,
 * then the wet and damp ramps, then this. It derives from all three, so
 * anything that rebuilds one of them must call this again. */
void tiles_sprites_night_build(void);

/* THE SEASON ON PLANTS: while a kind is set (PLANT_* in
 * sprite_ids.h), every sprite drawn without a look remap goes through that
 * kind's PLANT_REMAP, which turns the greens (the grass browns off, the
 * trees darken). -1 turns it off. The caller brackets the vegetation's
 * draws with it; the ground's own seasonal marks are drawn the same way. */
void tiles_sprites_plants(int kind);

/* A palette slot's colour at the night level in force, for flat fills that
 * must be a palette member (the wind's streaks on the water). */
uint32_t tiles_pal_colour(int slot);

/* WHICH NIGHT LEVEL THE NEXT DRAWS USE, 0 (daylight) .. SPR_NIGHT_LEVELS.
 *
 * A MODULE STATE RATHER THAN AN ARGUMENT, and that is a diff-size decision
 * taken deliberately: `tiles_draw_sprite_ex` has ~40 call sites in
 * `draw_world.c` and every one of them would have had to learn a second
 * lighting concept. Night is a property of the CELL, and `draw_world` draws
 * cell by cell, so one call per cell sets it for everything in that cell --
 * ground, prop, pawn and all. The UI never calls it, which is why the HUD
 * stays bright at night: a message line you cannot read in the dark is a
 * rule nobody agreed to. */
void tiles_sprites_night(unsigned level);

/* THE SAME TRANSFORM FOR A COLOUR THAT IS NOT IN THE ATLAS -- the fog fill,
 * the foam, a plate behind a badge. `fill_rect` takes a literal, so without
 * this the night would darken every sprite and leave the flat fills glowing,
 * which is the shape of a half-applied effect that looks like a bug in the
 * art. Applies the level `tiles_sprites_night` is holding. */
uint32_t tiles_night_colour(uint32_t c);

/* EXPANDED-SPRITE CACHE HITS AND MISSES SINCE THE LAST RESET.
 *
 * `[MEASURED, NOT ARGUED.]` Night multiplies the cache's key space by five,
 * and a direct-mapped cache that starts thrashing does not draw a wrong
 * picture -- it drops frames, which is invisible in a screenshot. So the cost
 * is counted rather than eyeballed. `--xcstats` prints it. */
void tiles_cache_stats(unsigned long *hits, unsigned long *misses);
void tiles_cache_stats_reset(void);

/* SELECTING BETWEEN THE TWO FAMILIES AT A DRAW, AND THE SIGN IS THE SELECTOR.
 *
 *     tint  > 0   WET   level -- seen through water, blue-shifted
 *     tint == 0   DRY
 *     tint  < 0   DAMP  level -- its own colour, darkened
 *
 * A SIGN RATHER THAN A SECOND PARAMETER because the two are MUTUALLY
 * EXCLUSIVE: ground under water is wet, ground the water has left is damp, and
 * nothing is both. A second argument would let a caller ask for both and mean
 * nothing by it.
 *
 * USE `TW_DAMP(level)` RATHER THAN WRITING THE MINUS. `wet` was a flag for
 * three milestones and every existing caller still passes a positive level or
 * zero -- so an unmarked negative at a call site is the one thing a reader
 * would skim past. */
#define TW_DAMP(level) (-(level))

/* Partial draw for the mid-depth sink: draw only the first `rows` source
 * rows (16 = whole sprite); `wet` selects the wet palette. */
void tiles_draw_sprite_ex(fb_t *fb, int x0, int y0, int idx, int scale,
                          int rows, int wet);

/* COLONIST APPEARANCE VARIATION, AS A REMAP BETWEEN PALETTE
 * MEMBERS. The people are drawn in base colours (skin, hair, shirt,
 * trousers) and variant `v` maps each onto another colour already in the
 * master palette, from the table pack2bin writes into sprite_ids.h
 * (`LOOK_SLOT_IDX`, `LOOK_TABLE`). Nothing is blended or appended, so a
 * colonist wears only palette colours, and their wet, damp and night forms
 * are the palette's own.
 *
 * Returns non-zero on success, zero if `n` is more variants than the table
 * holds; the caller then keeps the uniform colony. */
int tiles_sprites_look_variants(unsigned n);

/* Draw sprite `idx` with colonist variant `v`'s colours. Identical to
 * `tiles_draw_sprite_ex` except that the look slots are substituted for that
 * variant's colours. `v >= n` or variants never built draws the base. */
void tiles_draw_sprite_look(fb_t *fb, int x0, int y0, int idx, int scale,
                            int rows, int wet, unsigned v);

/* Arbitrary horizontal slice for the drawn faces: draw source rows
 * [src_y0, src_y0 + src_rows) of sprite `idx` at (x0, y0). The face
 * compositor stacks lip, fill and foot slices from different pack tiles to
 * reach any face height -- adaptation by slicing, every pixel the pack's.
 * src_y0 clamps into [0, 16); src_rows clamps to the remainder. */
void tiles_draw_sprite_slice(fb_t *fb, int x0, int y0, int idx, int scale,
                             int src_y0, int src_rows, int wet);

#endif /* TW_RENDER_TILES_H */
