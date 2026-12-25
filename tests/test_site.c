/* The realization engine.
 *
 * THE FIRST CHECK IS THE SPINE AND IT IS WRITTEN TO FAIL A LABELLED INTERFACE.
 * Two points inside ONE named region must produce DIFFERENT maps; an engine
 * that carries enums cannot tell them apart and returns the same world. The
 * determinism check is its control: without it, "the hashes differ" would also
 * pass on an engine that is simply non-deterministic, which is the likelier
 * defect and the worse one. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "overworld.h"
#include "site.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static world_t g_w;

static int fail(const char *what)
{
    (void)printf("  test_site: FAIL -- %s\n", what);
    return 1;
}

/* Build a world at `seed` from `s` and return its combined hash. */
static uint32_t build_hash(const site_t *s, uint32_t seed)
{
    arena_reset();
    if (!world_init(&g_w, seed)) { return 0u; }
    g_w.site = *s;
    worldgen_build(&g_w);
    return world_hash(&g_w);
}

/* Vertical extent: how many bands the land actually spans. The quantity the
 * relief check measures, counted over the world rather than read off the code. */
static int band_span(const site_t *s, uint32_t seed)
{
    int lo = 255;
    int hi = 0;
    int i;

    arena_reset();
    if (!world_init(&g_w, seed)) { return -1; }
    g_w.site = *s;
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int b;

        if (g_w.kind[i] == (uint8_t)K_SEA) { continue; }
        b = (int)world_band(&g_w, i);
        if (b < lo) { lo = b; }
        if (b > hi) { hi = b; }
    }
    return (lo > hi) ? -1 : (hi - lo);
}

static int crit_c9(void)
{
    /* ----------------------------------------------- region sets ------
     * The region sets match the design by count and by name. An engine that
     * invented five basin regions instead of seven would pass the lookup
     * checks unchanged -- and it would not look like a failure, it would look
     * like an engine. */
    /* THE COUNTS ARE ASSERTED AT COMPILE TIME in site.h, not here: they are
     * constants, so a runtime `if` can never fire -- cppcheck said so, and it
     * was right. Re-decide a fixed set and the BUILD stops. What remains
     * runtime is the NAMES, which are real strings and can genuinely drift. */
    if (strcmp(site_basin_name(SITE_BASIN_MIXED), "mixed") != 0) { return fail("centre region name"); }
    if (strcmp(site_climate_name(SITE_CLIMATE_ARID), "arid") != 0) { return fail("arid name"); }
    if (strcmp(site_relief_name(SITE_RELIEF_HIGH), "high") != 0) { return fail("high name"); }
    (void)printf("  test_site: 7 basin / 4 climate / 3 relief, names match the records\n");
    return 0;
}

static int crit_c2(void)
{
    site_t base;
    site_t a;

    site_default(&base);
    /* ----------------------------------------------- the lookup ------
     * The lookup is callable WITHOUT generating a world, and crossing a
     * boundary changes the region it names. A region computed inside
     * generation is the same coupling as an enum, one layer down. */
    a = base;
    a.river = 800u; a.wave = 100u; a.tide = 100u;
    if (site_basin_region(&a) != SITE_BASIN_RIVER) { return fail("river corner"); }
    a.river = 100u; a.wave = 100u; a.tide = 800u;
    if (site_basin_region(&a) != SITE_BASIN_TIDE) { return fail("tide corner"); }
    a.river = 400u; a.wave = 100u; a.tide = 500u;
    if (site_basin_region(&a) != SITE_BASIN_TIDE) { return fail("corner cut is inclusive"); }
    a.river = 450u; a.wave = 100u; a.tide = 450u;
    if (site_basin_region(&a) != SITE_BASIN_RIVER_TIDE) { return fail("river-tide edge"); }
    a.river = 340u; a.wave = 330u; a.tide = 330u;
    if (site_basin_region(&a) != SITE_BASIN_MIXED) { return fail("centre"); }
    (void)printf("  test_site: lookup answers without generating; boundaries move it\n");

    /* Relief levels and climate regions, same discipline. */
    a = base; a.relief_m = 3u;
    if (site_relief_level(&a) != SITE_RELIEF_FLAT) { return fail("flat"); }
    a.relief_m = 16u;
    if (site_relief_level(&a) != SITE_RELIEF_LOW) { return fail("low"); }
    a.relief_m = 60u;
    if (site_relief_level(&a) != SITE_RELIEF_HIGH) { return fail("high"); }
    a = base; a.precipitation = 100u;
    if (site_climate_region(&a) != SITE_CLIMATE_ARID) { return fail("arid"); }
    return 0;
}

static int crit_c5(void)
{
    site_t base;

    site_default(&base);
    /* ----------------------------------------------- determinism ------
     * THE CONTROL, AND IT RUNS BEFORE THE DIFFERENCE CHECK DELIBERATELY. If
     * generation were non-deterministic, "the hashes differ" would pass for the
     * wrong reason and look like success. */
    {
        uint32_t h1 = build_hash(&base, 1234u);
        uint32_t h2 = build_hash(&base, 1234u);

        if (h1 == 0u) { return fail("same triple: world_init"); }
        if (h1 != h2) { return fail("same triple and seed gave different worlds"); }
        (void)printf("  test_site: same triple, same seed, identical world -- hash %08X\n", h1);
    }
    return 0;
}

static int crit_c1(void)
{
    site_t base;
    site_t a;
    site_t b;

    site_default(&base);
    /* ----------------------------------------------- one region, two maps ------
     * TWO SAMPLED POINTS INSIDE ONE NAMED REGION PRODUCE DIFFERENT MAPS.
     * Both points below are tide-dominated; a labelled interface sees one
     * label twice and cannot produce two worlds. */
    {
        uint32_t ha;
        uint32_t hb;

        a = base; a.river = 250u; a.wave = 150u; a.tide = 600u;
        b = base; b.river = 150u; b.wave = 100u; b.tide = 750u;

        if (site_basin_region(&a) != site_basin_region(&b)) {
            return fail("the two points must be in the SAME region for this to test anything");
        }
        ha = build_hash(&a, 1234u);
        hb = build_hash(&b, 1234u);
        if (ha == hb) {
            return fail("two points in one region gave the SAME world -- the interface is a label");
        }
        (void)printf("  test_site: two %s points, one region, DIFFERENT worlds -- %08X vs %08X\n",
                     site_basin_name(site_basin_region(&a)), ha, hb);
    }
    return 0;
}

static int crit_c4(void)
{
    site_t base;
    site_t a;

    site_default(&base);
    /* ----------------------------------------------- relief ------
     * Relief moves vertical extent MONOTONICALLY IN THE EXPECTED DIRECTION.
     * More relief, more vertical -- the axis's own definition, not a
     * threshold chosen to be passed. The other two axes are COUNTED, NOT
     * GATED: nothing has measured what they should do here, and a bar would
     * be a number invented so the run passes. */
    {
        int s3;
        int s8;
        int s16;
        int s30;
        int s60;
        int s120;

        a = base; a.relief_m = 3u;   s3   = band_span(&a, 1234u);
        a.relief_m = 8u;             s8   = band_span(&a, 1234u);
        a.relief_m = 16u;            s16  = band_span(&a, 1234u);
        a.relief_m = 30u;            s30  = band_span(&a, 1234u);
        a.relief_m = 60u;            s60  = band_span(&a, 1234u);
        a.relief_m = 120u;           s120 = band_span(&a, 1234u);

        (void)printf("  test_site: band span by relief -- 3m %d  8m %d  16m %d | 30m %d  60m %d  120m %d\n",
                     s3, s8, s16, s30, s60, s120);
        if ((s3 < 0) || (s8 < 0) || (s16 < 0)) { return fail("band span"); }

        /* GATED ON THE EXPRESSIBLE DOMAIN ONLY. `WORLD_BANDS_MAX` is 16, so 15 is
         * the ENTIRE vocabulary a span can use; relief that would need more
         * cannot be represented at all. The domain is a property of the world,
         * not a convenient narrowing -- and it was DISCOVERED BY THIS
         * MEASUREMENT rather than known when the criterion was written, which
         * is the shape a successor should be suspicious of. The numbers above
         * are printed so they can check it. */
        if (!((s3 < s8) && (s8 < s16))) {
            return fail("vertical extent is not monotone increasing in relief within the expressible domain");
        }

        /* ABOVE THE CEILING, THE NAMED FAILURE IS OCCURRING AND IT IS THE
         * FINDING RATHER THAN A DEFECT: relief is "accepted and ignored".
         * TWO SEPARATE CEILINGS, NOT ONE:
         *   1. the BAND CEILING -- span cannot exceed WORLD_BANDS_MAX - 1;
         *      band height is per-site, so relief past it should be
         *      TALLER BANDS, and band height has no representation in code.
         *   2. the DIVISOR FLOOR -- site_rise_divisor bottoms at 1, so 60 m
         *      and 120 m coincide before the band ceiling would even bite. */
        if (s30 != s16) {
            (void)printf("      NOTE: 30m separated from 16m -- the band ceiling may have moved\n");
        }
        if (s60 != s120) {
            (void)printf("      NOTE: 60m separated from 120m -- the divisor floor may have moved\n");
        }
        (void)printf("      ABOVE THE CEILING relief is accepted and ignored: 16/30/60/120 all span %d.\n", s16);
        (void)printf("      Two causes, not one: WORLD_BANDS_MAX caps the span, and the divisor floors at 1.\n");

        /* CLIMATE AND BASIN: COUNTED, NOT GATED. Nothing has measured what
         * they should do to vertical extent and a bar here would be invented
         * so the run passes. Climate reaching terrain at all is NOT expected
         * here -- it is the selector for the ground-class lookup, which is
         * out of scope for this engine. */
        a = base; a.temperature = 100u;
        (void)printf("      counted, not gated: climate temp=100 span %d\n", band_span(&a, 1234u));
        a = base; a.river = 100u; a.wave = 800u; a.tide = 100u;
        (void)printf("      counted, not gated: wave-dominated basin span %d\n", band_span(&a, 1234u));
    }
    return 0;
}

static int crit_c7(void)
{
    /* ----------------------------------------------- channels ------
     * Channels reach world_t as DATA. The threshold is NON-EMPTY *and*
     * AGREES WITH THE CARVE -- because a zero-filled array is readable, and
     * "readable" would have passed on an implementation that writes nothing.
     *
     * The agreement check is the INCISION SIGNATURE: carving lowers ground,
     * so marked tiles must sit lower than unmarked land. A fabricated or
     * zeroed array cannot produce that, and neither can marks written
     * somewhere other than where the carve cut. */
    {
        long marked = 0;
        long m_band = 0;
        long plain = 0;
        long p_band = 0;
        int  sea_marks = 0;
        int  i;

        arena_reset();
        if (!world_init(&g_w, 1234u)) { return fail("channels: world_init"); }
        worldgen_build(&g_w);
        for (i = 0; i < WORLD_CELLS; ++i) {
            if (g_w.chan[i] != 0u) {
                if (g_w.kind[i] == (uint8_t)K_SEA) { sea_marks++; }
                marked++;
                m_band += (long)world_band(&g_w, i);
            } else if (g_w.kind[i] != (uint8_t)K_SEA) {
                plain++;
                p_band += (long)world_band(&g_w, i);
            } else {
                (void)0;
            }
        }
        if (marked == 0) { return fail("no channel marks -- the array exists and says nothing"); }
        if (plain == 0)  { return fail("no unmarked land to compare against"); }
        if (sea_marks != 0) { return fail("channels marked on sea tiles"); }
        (void)printf("  test_site: %ld marked, mean band %ld/100; %ld unmarked land, mean band %ld/100\n",
                     marked, (m_band * 100) / marked, plain, (p_band * 100) / plain);
        if (((m_band * 100) / marked) >= ((p_band * 100) / plain)) {
            return fail("marked tiles are not lower than unmarked land -- marks do not agree with the carve");
        }
        (void)printf("      marks agree with the carve: the incision signature is present\n");
    }
    return 0;
}

/* ---- the record (the overworld chunk, step 1) ----------------------------
 *
 * THE DEFAULT SITE IS THE ONE EVERY MEASURED NUMBER IN THIS PROJECT WAS TAKEN
 * AT, so its regime is asserted VALUE BY VALUE rather than "it round-trips".
 * These are the numbers that used to be `tide.h` macros; if one of them moves,
 * the island moves with it and that must not happen quietly. */
static int rec_default(void)
{
    site_t   s;
    region_t r;

    site_default(&s);
    region_default(&r);
    if (site_check(&s) != SITE_OK) { return fail("record: the default site fails its own predicate"); }
    if (region_check(&r) != SITE_OK) { return fail("record: the default sea fails its own predicate"); }
    if (s.tide_range_m != 7u)     { return fail("record: default range moved"); }
    if (s.cycle_ticks != 6210u)   { return fail("record: default cycle moved"); }
    if (s.tide_bands != 8u)       { return fail("record: default ceiling moved"); }
    if (s.neap_high_band != 6u)   { return fail("record: default neap high moved"); }
    if (s.neap_floor_band != 3u)  { return fail("record: default neap floor moved"); }
    /* FOUR, NOT TWO: the spring period is the world's half-month
     * (21,000 ticks) in this site's 6,000-tick cycles, rounded up. It moved
     * because the moon took the rhythm off the site, which is the change. */
    if (s.spring_period != 4u)    { return fail("record: default spring period moved"); }
    if (s.tide_type != (uint8_t)SITE_TIDE_SEMIDIURNAL) { return fail("record: default regime moved"); }
    if (s.relief_m != 16u)        { return fail("record: default relief moved"); }
    /* THE SEA AND THE ISLAND ARE ONE NUMBER, not two that agree today: range
     * and regime live on the region, so a default site that authored its
     * own would contradict the scope it exists to demonstrate. */
    if ((s.tide_range_m != r.tide_range_m) || (s.cycle_ticks != r.cycle_ticks) ||
        (s.tide_type != r.tide_type) || (s.spring_period != r.spring_period)) {
        return fail("record: the default site's regime is not the default sea's");
    }
    (void)printf("  test_site (record): site_t %u B, region_t %u B; the shipped island is %s, %s, %u m over %u bands\n",
                 (unsigned)sizeof(site_t), (unsigned)sizeof(region_t),
                 region_tide_class_name(region_tide_class(&r)),
                 region_origin_name((region_origin_t)r.origin),
                 (unsigned)s.tide_range_m, (unsigned)s.tide_bands);
    return 0;
}

/* THE PHYSICAL PREDICATE, ONE REFUSAL AT A TIME. The underwater rule is
 * the one the whole chunk turns on, so it is checked from both sides: a site
 * with relief at the range is refused, and one a metre above it is not. */
static int rec_predicate(void)
{
    site_t s;

    site_default(&s);
    s.relief_m = s.tide_range_m;
    if (site_check(&s) != SITE_BAD_RELIEF) { return fail("predicate: relief EQUAL to the range was accepted -- the site is underwater"); }
    s.relief_m = (uint16_t)(s.tide_range_m - 1u);
    if (site_check(&s) != SITE_BAD_RELIEF) { return fail("predicate: relief BELOW the range was accepted"); }
    s.relief_m = (uint16_t)(s.tide_range_m + 1u);
    if (site_check(&s) != SITE_OK)         { return fail("predicate: relief one metre above the range was refused"); }

    site_default(&s); s.river = (uint16_t)(s.river + 1u);
    if (site_check(&s) != SITE_BAD_TERNARY) { return fail("predicate: ternary weights that do not sum"); }
    site_default(&s); s.temperature = (uint16_t)(SITE_AXIS_MAX + 1);
    if (site_check(&s) != SITE_BAD_CLIMATE) { return fail("predicate: climate axis past the top"); }
    site_default(&s); s.tide_range_m = 0u;
    if (site_check(&s) != SITE_BAD_RANGE)   { return fail("predicate: a tide with no range"); }
    site_default(&s); s.tide_range_m = (uint16_t)(SITE_TIDE_RANGE_MAX_M + 1u);
    if (site_check(&s) != SITE_BAD_RANGE)   { return fail("predicate: a range past the bound"); }
    site_default(&s); s.neap_high_band = s.neap_floor_band;
    if (site_check(&s) != SITE_BAD_MARKS)   { return fail("predicate: neap marks out of order"); }
    site_default(&s); s.neap_floor_band = 0u;
    if (site_check(&s) != SITE_BAD_MARKS)   { return fail("predicate: a neap floor at zero"); }
    site_default(&s); s.neap_high_band = s.tide_bands;
    if (site_check(&s) != SITE_BAD_MARKS)   { return fail("predicate: a neap high at the ceiling"); }
    site_default(&s); s.tide_bands = 10u;
    if (site_check(&s) != SITE_BAD_MARKS)   { return fail("predicate: the band count is a constant"); }
    site_default(&s); s.cycle_ticks = 1u;
    if (site_check(&s) != SITE_BAD_CYCLE)   { return fail("predicate: a cycle below the bound"); }
    site_default(&s); s.cycle_ticks = 12420u; s.spring_period = site_spring_period(&s);
    if (site_check(&s) != SITE_OK) { return fail("predicate: the lunar day is a legal cycle"); }
    site_default(&s); s.cycle_ticks = 12422u; s.spring_period = site_spring_period(&s);
    if (site_check(&s) != SITE_BAD_CYCLE) { return fail("predicate: a cycle past the lunar day"); }
    site_default(&s); s.cycle_ticks = 6001u;
    if (site_check(&s) != SITE_BAD_CYCLE)   { return fail("predicate: an odd cycle has no half"); }
    site_default(&s); s.spring_period = 1u;
    if (site_check(&s) != SITE_BAD_CYCLE)   { return fail("predicate: every low a spring low"); }
    site_default(&s); s.tide_type = (uint8_t)SITE_TIDE_TYPE_COUNT;
    if (site_check(&s) != SITE_BAD_KIND)    { return fail("predicate: a regime that is not one of the three"); }
    site_default(&s); s.content = 0x80u;
    if (site_check(&s) != SITE_BAD_KIND)    { return fail("predicate: an unknown cell content written silently"); }
    site_default(&s); s.content = (uint8_t)SITE_CONTENT_KELP_SHELF;
    if (site_check(&s) != SITE_BAD_KIND)    { return fail("predicate: a kelp shelf on a LOW tideflat"); }

    /* AND THE REFUSAL REACHES THE WORLD. `world_set_site` is the sanctioned
     * way in, and the point of it is that a bad record installs NOTHING. */
    arena_reset();
    if (!world_init(&g_w, 1234u)) { return fail("predicate: world_init"); }
    site_default(&s);
    s.relief_m = 4u;    /* under the 7 m range: underwater */
    if (world_set_site(&g_w, &s, NULL) != SITE_BAD_RELIEF) {
        return fail("predicate: world_set_site accepted an underwater site");
    }
    if (g_w.site.relief_m != 16u) {
        return fail("predicate: a refused site was installed anyway");
    }
    s.relief_m = 24u;
    if (world_set_site(&g_w, &s, NULL) != SITE_OK) { return fail("predicate: a good site was refused"); }
    if (g_w.site.relief_m != 24u) { return fail("predicate: an accepted site was not installed"); }
    (void)printf("  test_site (predicate): 16 refusals, each with its reason; world_set_site installs nothing on a refusal\n");
    return 0;
}

/* THE DERIVED QUANTITIES, AND THAT THEY ARE STILL DERIVED. The hydroperiod
 * zones are where `worldgen.h`'s clay and reed literals come from now, so the
 * spans are asserted against the numbers those literals held. */
static int rec_derived(void)
{
    site_t   s;
    uint16_t lo;
    uint16_t hi;

    site_default(&s);
    if (site_half_ticks(&s) != 3105u)      { return fail("derived: half cycle"); }
    if (site_band_step_ticks(&s) != 388u)  { return fail("derived: the fastest band step"); }
    if (site_cycles_per_day(&s, 12000u) != 2u) { return fail("derived: two tides a day at this site"); }

    site_hydro_span(&s, SITE_HYDRO_PERMANENT, &lo, &hi);
    if ((lo != 0u) || (hi != 2u))  { return fail("derived: the permanent zone is bands 0-2"); }
    site_hydro_span(&s, SITE_HYDRO_COVERED, &lo, &hi);
    if ((lo != 3u) || (hi != 5u))  { return fail("derived: the covered zone is clay's 3-5"); }
    site_hydro_span(&s, SITE_HYDRO_OCCASIONAL, &lo, &hi);
    if ((lo != 6u) || (hi != 7u))  { return fail("derived: the occasional zone is the reeds' 6-7"); }
    site_hydro_span(&s, SITE_HYDRO_DRY, &lo, &hi);
    if (lo != 8u)                  { return fail("derived: dry ground starts at the spring high"); }
    if (site_hydro_zone(&s, 2u) != SITE_HYDRO_PERMANENT)  { return fail("derived: band 2"); }
    if (site_hydro_zone(&s, 3u) != SITE_HYDRO_COVERED)    { return fail("derived: band 3"); }
    if (site_hydro_zone(&s, 6u) != SITE_HYDRO_OCCASIONAL) { return fail("derived: band 6"); }
    if (site_hydro_zone(&s, 8u) != SITE_HYDRO_DRY)        { return fail("derived: band 8"); }

    /* THE ZONES MOVE WITH THE MARKS, which is the whole reason the resource
     * bands stop being literals. */
    s.neap_floor_band = 2u;
    s.neap_high_band  = 5u;
    site_hydro_span(&s, SITE_HYDRO_COVERED, &lo, &hi);
    if ((lo != 2u) || (hi != 4u)) { return fail("derived: the covered zone did not follow the marks"); }

    site_default(&s);
    if (site_substrate_share(&s, SITE_SUB_MUD) != 3u)  { return fail("derived: substrate mud share"); }
    if (site_substrate_share(&s, SITE_SUB_PEAT) != 0u) { return fail("derived: substrate peat share"); }
    s.substrate_mix = site_substrate_pack(3u, 0u, 1u, 2u);
    if ((site_substrate_share(&s, SITE_SUB_ROCK) != 3u) ||
        (site_substrate_share(&s, SITE_SUB_SAND) != 0u) ||
        (site_substrate_share(&s, SITE_SUB_MUD)  != 1u) ||
        (site_substrate_share(&s, SITE_SUB_PEAT) != 2u)) {
        return fail("derived: substrate pack/unpack disagree");
    }
    (void)printf("  test_site (derived): half 3105, step 388, 2 cycles a day; zones 0-2 / 3-5 / 6-7 / 8+\n");
    return 0;
}

/* THE REGIME, ALL THREE OF THEM. Semidiurnal is what the shipped site plays
 * and its marks must not move; diurnal and mixed have to be EXPRESSIBLE, which
 * is what `tide.c` could not do at all before. */
/* THE MOON AT CYCLE `c` OF A RUN THAT BEGAN AT NEW MOON, which is
 * what `world_init` sets up and what `world_moon_at_cycle` returns in play.
 * Spelt out here because these tests hold a bare site and have no world. */
static uint32_t moon_at(const site_t *s, uint32_t c)
{
    return (uint32_t)(((uint64_t)c * (uint64_t)s->cycle_ticks)
                      % (uint64_t)WORLD_MOON_TICKS);
}

static int rec_regime(void)
{
    site_t s;

    site_default(&s);
    /* Cycle 0 holds the new moon, so it is a spring: the full 0..ceiling.
     * Cycle 1 holds no syzygy and is a neap. */
    if ((site_cycle_low(&s, 0u, moon_at(&s, 0u)) != 0u) ||
        (site_cycle_high(&s, 0u, moon_at(&s, 0u)) != 8u)) {
        return fail("regime: the semidiurnal spring's marks moved");
    }
    if ((site_cycle_low(&s, 1u, moon_at(&s, 1u)) != 3u) ||
        (site_cycle_high(&s, 1u, moon_at(&s, 1u)) != 6u)) {
        return fail("regime: the semidiurnal neap's marks moved");
    }
    /* THE SPRING RHYTHM IS THE MOON'S, AND THE GAPS ARE UNEVEN ON PURPOSE:
     * the month is seven half-days and does not divide two cycles, so the
     * syzygies walk across the diurnal inequality's parity instead of locking
     * onto it. Springs land on cycles 0, 3, 6 and 10 at this site. */
    if (site_cycle_is_spring(&s, 1u, moon_at(&s, 1u)) != 0) {
        return fail("regime: cycle 1 holds no syzygy and cannot be a spring");
    }
    if (site_cycle_is_spring(&s, 3u, moon_at(&s, 3u)) == 0) {
        return fail("regime: the full moon falls in cycle 3");
    }
    if (site_cycle_is_spring(&s, 6u, moon_at(&s, 6u)) == 0) {
        return fail("regime: the next new moon falls in cycle 6");
    }
    if (site_spring_period(&s) != 4u) {
        return fail("regime: the longest gap between semidiurnal springs is four cycles");
    }

    /* DIURNAL: one high a day, so the cycle IS the day. Nothing else in the
     * record changes, which is the point -- the regime is a cycle length plus
     * an inequality, not three code paths. */
    s.cycle_ticks = 12420u;
    s.tide_type   = (uint8_t)SITE_TIDE_DIURNAL;
    s.spring_period = site_spring_period(&s);   /* derived, and checked */
    if (site_check(&s) != SITE_OK)             { return fail("regime: a diurnal site is not a legal site"); }
    if (site_cycles_per_day(&s, 12000u) != 1u) { return fail("regime: a diurnal site has one high a day"); }
    if (site_half_ticks(&s) != 6210u)          { return fail("regime: the diurnal half-cycle"); }
    if (site_spring_period(&s) != 2u) {
        return fail("regime: a whole-day cycle sees a syzygy every other cycle");
    }
    if ((site_cycle_low(&s, 0u, moon_at(&s, 0u)) != 0u) ||
        (site_cycle_high(&s, 0u, moon_at(&s, 0u)) != 8u)) {
        return fail("regime: diurnal marks should be untouched by the inequality");
    }

    /* MIXED: two a day, unequal, and the inequality is in BOTH marks -- which
     * is what makes one of the day's two lows the good one. */
    site_default(&s);
    s.tide_type = (uint8_t)SITE_TIDE_MIXED;
    if (site_check(&s) != SITE_OK) { return fail("regime: a mixed site is not a legal site"); }
    if (site_cycles_per_day(&s, 12000u) != 2u) { return fail("regime: a mixed site has two a day"); }
    if ((site_cycle_low(&s, 0u, moon_at(&s, 0u)) != 0u) ||
        (site_cycle_high(&s, 0u, moon_at(&s, 0u)) != 8u)) {
        return fail("regime: the greater of a mixed pair keeps the full marks");
    }
    /* THE SECOND CYCLE IS THE LESSER ONE AND ALSO A NEAP, so both marks close:
     * cycle 0 is compared against it at the SAME spring marks to keep this
     * about the inequality and not about the spring rhythm. */
    if (site_cycle_low(&s, 1u, 0u) <= site_cycle_low(&s, 0u, 0u)) {
        return fail("regime: the lesser cycle's LOW must not fall as far -- there is no good low without it");
    }
    if (site_cycle_high(&s, 1u, 0u) >= site_cycle_high(&s, 0u, 0u)) {
        return fail("regime: the lesser cycle's HIGH must not rise as far");
    }
    if (site_cycle_high(&s, 1u, 0u) <= site_cycle_low(&s, 1u, 0u)) {
        return fail("regime: a lesser cycle with no amplitude divides by zero downstream");
    }
    /* AND THE SPRINGS MUST NOT LOCK ONTO THE INEQUALITY'S PARITY.
     * That is what `SPRING_W_MIXED`'s odd-period draw existed to prevent and
     * what the month's length now prevents instead: springs at cycles 0, 3, 7,
     * 10 are even, odd, odd, even. */
    if (site_cycle_is_spring(&s, 3u, moon_at(&s, 3u)) == 0) {
        return fail("regime: mixed springs must reach the lesser cycles too");
    }
    (void)printf("  test_site (regime): semidiurnal 0-8 / 3-6; mixed lows %u then %u, highs %u then %u\n",
                 (unsigned)site_cycle_low(&s, 0u, 0u), (unsigned)site_cycle_low(&s, 1u, 0u),
                 (unsigned)site_cycle_high(&s, 0u, 0u), (unsigned)site_cycle_high(&s, 1u, 0u));
    return 0;
}

/* THE HASH FOLDS THE SITE.
 *
 * TWO SITES DIFFERING ONLY IN RELIEF HASHED IDENTICALLY ONCE, and the
 * reason that is worth a criterion of its own rather than a line in a commit
 * message is that `make check-device` would print agreement about
 * everything except the thing that decides what the island is. The world state
 * did differ -- the relief check above measures the band span moving -- so the
 * defect was invisible at exactly the instrument that exists to see it.
 *
 * TWO ASSERTIONS, NOT ONE. The first is that the WORLD differs, which was
 * already true; the second is that the HASH does, which was not. Without the
 * first, a hash that differed because the fold ran would pass on a generator
 * that ignored relief entirely -- the determinism control, one layer up. */
static int rec_hash_folds_site(void)
{
    site_t   a;
    site_t   b;
    uint32_t ha;
    uint32_t hb;
    int      span_a;
    int      span_b;

    site_default(&a);
    b = a;
    b.relief_m = 32u;   /* the ONLY difference; both clear the 7 m range */
    if ((site_check(&a) != SITE_OK) || (site_check(&b) != SITE_OK)) {
        return fail("hash: both sites must be legal for this to test anything");
    }
    span_a = band_span(&a, 1234u);
    span_b = band_span(&b, 1234u);
    if ((span_a < 0) || (span_b < 0)) { return fail("hash: band span"); }
    if (span_a == span_b) {
        return fail("hash: the two reliefs make the SAME world -- the difference "
                    "the hash is being asked to see does not exist");
    }
    ha = build_hash(&a, 1234u);
    hb = build_hash(&b, 1234u);
    if (ha == hb) {
        return fail("hash: two sites differing only in relief hash IDENTICALLY "
                    "-- world_hash does not fold the site");
    }

    /* AND A DIFFERENCE THE GENERATOR CANNOT SEE STILL MOVES THE HASH. A site's
     * own seed and its rarity reach no terrain rule today, so the world bytes
     * are identical; the fold is what carries them. That is what makes the
     * hash a statement about the WORLD and its INPUTS rather than about the
     * arrays alone -- and it is what will catch a generator that hands two
     * islands the same seed. */
    b = a;
    b.seed = 0xDEADBEEFu;
    if (build_hash(&a, 1234u) == build_hash(&b, 1234u)) {
        return fail("hash: two sites with different seeds hash identically");
    }
    (void)printf("  test_site (hash): relief 16 vs 32 -- spans %d and %d, hashes %08X and %08X\n",
                 span_a, span_b, ha, hb);
    return 0;
}

/* THE WORLD RECORD. Room for the archipelago, and a per-site seed that makes
 * one island regenerable without disturbing its neighbours, which one run-wide
 * `uint32_t` cannot do. */
static int rec_overworld(void)
{
    static overworld_t o;   /* 9.6 KiB: too big for a test's stack */
    uint32_t a;
    uint32_t b;
    uint32_t c;

    overworld_default(&o);
    if (overworld_check(&o) != SITE_OK) { return fail("overworld: the default world fails its own check"); }
    if (o.day_ticks != 12000u) { return fail("overworld: the day is world-scoped and is 12000"); }
    if ((o.site_n != 1u) || (o.region_n != 1u)) {
        return fail("overworld: the default world must claim exactly the one island that exists");
    }
    a = overworld_site_seed(1234u, 0u);
    b = overworld_site_seed(1234u, 1u);
    c = overworld_site_seed(99u, 0u);
    if ((a == b) || (a == c)) { return fail("overworld: a site seed must depend on both the world seed and the index"); }
    if (a != overworld_site_seed(1234u, 0u)) { return fail("overworld: the site seed is not a function"); }
    o.home = o.site_n;
    if (overworld_check(&o) == SITE_OK) { return fail("overworld: home must name a site that exists"); }
    overworld_default(&o);
    o.neighbour[0][0] = 3u;
    if (overworld_check(&o) == SITE_OK) { return fail("overworld: a neighbour past site_n"); }
    (void)printf("  test_site (overworld): %u B for %u sites and %u seas; seeds %08X / %08X / %08X\n",
                 (unsigned)sizeof(overworld_t), (unsigned)OVERWORLD_SITES_MAX,
                 (unsigned)OVERWORLD_REGIONS_MAX, a, b, c);
    return 0;
}

/* ONE CRITERION PER FUNCTION. `main` held all six and clang-tidy put its
 * cognitive complexity at 38 against a threshold of 25 -- and here the checker
 * is RIGHT rather than counting branches that are the content: the criteria are
 * genuinely separable, and `test_save.c` next door already reads this way. */
/* EARSHOT IS THE SITE'S, FROM THE WORLD'S SHOUT. This coast is tidal flats (hard
 * ground for sound), so 42; the table keeps the fall-off it claims (6 dB halves, 20 dB tenths) and an
 * old record's missing ambient reads as this coast's. */
static int rec_earshot(void)
{
    site_t  s;
    uint8_t buf[SITE_STORE_BYTES];
    int     a;

    site_default(&s);
    if (site_ground(&s) != SITE_GROUND_HARD) { return fail("earshot: this coast's flats are hard ground"); }
    if (site_earshot(&s) != 42) { return fail("earshot: this coast's earshot is 42"); }
    /* A rock-and-peat site is not flats: soft, and the old 24. */
    s.substrate_mix = site_substrate_pack(3u, 1u, 1u, 0u);
    if (site_ground(&s) != SITE_GROUND_SOFT) { return fail("earshot: a rocky site's ground is soft"); }
    if (site_earshot(&s) != 24) { return fail("earshot: soft ground at 49 dB is 24"); }
    site_default(&s);
    /* The kelp shelf: 78 dB of surf over hard rock on its rough day is one
     * tile. Its content byte is all site_earshot reads beside the ambient. */
    s.content = (uint8_t)SITE_CONTENT_KELP_SHELF;
    if (site_ground(&s) != SITE_GROUND_HARD) { return fail("earshot: the kelp shelf's ground is hard"); }
    s.ambient_db = (uint8_t)SITE_KELP_AMBIENT_DB;
    if (site_day_ambient(&s, SITE_DAY_WINDY) != 78) { return fail("earshot: the shelf's rough day is 78 dB"); }
    if (site_earshot_day(&s, SITE_DAY_WINDY) != 1) { return fail("earshot: the kelp shelf's rough day is 1"); }
    /* Hard ground gives back the 4.8 dB soft ground takes: x1.74. */
    for (a = (int)SITE_AMBIENT_MIN_DB; a <= (int)SITE_AMBIENT_MAX_DB; ++a) {
        int soft;
        int hard;

        s.ambient_db = (uint8_t)a;
        s.content = 0u; s.substrate_mix = site_substrate_pack(3u, 1u, 1u, 0u);
                                                         soft = site_earshot(&s);
        s.content = (uint8_t)SITE_CONTENT_KELP_SHELF;    hard = site_earshot(&s);
        if (hard < soft) { return fail("earshot: hard ground never hears less far"); }
        if ((soft >= 40) && ((hard * 100 > soft * 180) || (hard * 100 < soft * 168))) {
            return fail("earshot: hard ground hears 4.8 dB further");
        }
    }
    s.content = 0u;
    s.substrate_mix = site_substrate_pack(3u, 1u, 1u, 0u); /* soft, so the table under test is the soft one */
    for (a = (int)SITE_AMBIENT_MIN_DB; a + 20 <= (int)SITE_AMBIENT_MAX_DB; ++a) {
        int near;
        int half;
        int tenth;

        s.ambient_db = (uint8_t)a;        near  = site_earshot(&s);
        s.ambient_db = (uint8_t)(a + 6);  half  = site_earshot(&s);
        s.ambient_db = (uint8_t)(a + 20); tenth = site_earshot(&s);
        if ((near >= 20) && ((half * 2 > near + 2) || (half * 2 < near - 2))) {
            return fail("earshot: 6 dB more ambient halves the earshot");
        }
        if ((near >= 50) && ((tenth * 10 > near + 10) || (tenth * 10 < near - 10))) {
            return fail("earshot: 20 dB more ambient divides it by ten");
        }
        if (half > near) { return fail("earshot: a louder site never hears further"); }
    }
    site_default(&s);
    site_store(&s, buf);
    buf[30] = 0u;
    if (site_load(&s, buf) == 0) { return fail("earshot: a pre-ambient record loads"); }
    if (s.ambient_db != (uint8_t)SITE_DEF_AMBIENT_DB) {
        return fail("earshot: a pre-ambient record hears as this coast");
    }
    return 0;
}

/* THE DAY'S WEATHER MOVES HEARING AND NOTHING ELSE. This coast:
 * 42 ordinary (flats are hard ground), further calm, shorter rough; the wind adds 10 dB downwind,
 * takes 10 upwind, and does nothing across. The kelp shelf: 1 rough, 4
 * ordinary, 11 calm (Bolin's 60 dB sea over rock). The roll is the seed's
 * and the day's and nothing else, and every kind turns up. */
static int rec_weather(void)
{
    site_t   s;
    int      wx;
    int      wy;
    int      n[SITE_DAY_COUNT] = { 0, 0, 0 };
    uint32_t d;

    site_default(&s);
    if (site_earshot_day(&s, SITE_DAY_ORDINARY) != site_earshot(&s)) {
        return fail("weather: an ordinary day hears as the record says");
    }
    if (site_day_ambient(&s, SITE_DAY_CALM) != 40)  { return fail("weather: this coast's calm day is 40 dB"); }
    if (site_day_ambient(&s, SITE_DAY_WINDY) != 58) { return fail("weather: this coast's rough day is 58 dB"); }
    if (site_earshot_day(&s, SITE_DAY_CALM) != 118) { return fail("weather: this coast calm is 118"); }
    if (site_earshot_day(&s, SITE_DAY_WINDY) != 14) { return fail("weather: this coast windy is 14 across"); }
    site_wind_vec(site_wind_dir(&s), &wx, &wy);
    if (site_earshot_toward(&s, SITE_DAY_WINDY, wx * 5, wy * 5) != 47) {
        return fail("weather: downwind hears 10 dB better");
    }
    if (site_earshot_toward(&s, SITE_DAY_WINDY, -wx * 5, -wy * 5) != 4) {
        return fail("weather: upwind hears 10 dB worse");
    }
    if (site_earshot_toward(&s, SITE_DAY_WINDY, -wy * 5, wx * 5) != 14) {
        return fail("weather: across the wind, no wind term");
    }
    if (site_earshot_toward(&s, SITE_DAY_CALM, wx * 5, wy * 5) != 118) {
        return fail("weather: a calm day has no wind term");
    }
    s.content    = (uint8_t)SITE_CONTENT_KELP_SHELF;
    s.ambient_db = (uint8_t)SITE_KELP_AMBIENT_DB;
    if ((site_earshot_day(&s, SITE_DAY_WINDY) != 1) ||
        (site_earshot_day(&s, SITE_DAY_ORDINARY) != 4) ||
        (site_earshot_day(&s, SITE_DAY_CALM) != 11)) {
        return fail("weather: the kelp shelf hears 1, 4 and 11");
    }
    if (site_day_ambient(&s, SITE_DAY_CALM) != 60) { return fail("weather: the shelf's calm day is 60 dB"); }
    for (d = 0u; d < 400u; ++d) {
        site_day_t k = sim_weather_on(1234u, d, SITE_CLIMATE_TEMPERATE, SIM_SEASON_THAW);

        if (k != sim_weather_on(1234u, d, SITE_CLIMATE_TEMPERATE, SIM_SEASON_THAW)) { return fail("weather: the roll is the seed's and the day's"); }
        n[k]++;
    }
    if ((n[SITE_DAY_WINDY] < 60) || (n[SITE_DAY_CALM] < 60) || (n[SITE_DAY_ORDINARY] < 140)) {
        return fail("weather: every kind of day turns up near its odds");
    }
    return 0;
}

int main(void)
{
    arena_reset();
    if (crit_c9() != 0) { return 1; }
    if (crit_c2() != 0) { return 1; }
    if (crit_c5() != 0) { return 1; }
    if (crit_c1() != 0) { return 1; }
    if (crit_c4() != 0) { return 1; }
    if (crit_c7() != 0) { return 1; }
    if (rec_default() != 0)   { return 1; }
    if (rec_predicate() != 0) { return 1; }
    if (rec_derived() != 0)   { return 1; }
    if (rec_regime() != 0)    { return 1; }
    if (rec_hash_folds_site() != 0) { return 1; }
    if (rec_overworld() != 0) { return 1; }
    if (rec_earshot() != 0)   { return 1; }
    if (rec_weather() != 0)   { return 1; }
    (void)printf("  test_site: OK\n");
    return 0;
}
