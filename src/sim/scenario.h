#ifndef TW_SIM_SCENARIO_H
#define TW_SIM_SCENARIO_H

#include <stdint.h>

#include "sim.h"
#include "world.h"

/* The determinism scenario, in ONE place.
 *
 * `make check-device` compares a hash computed on the host against one
 * computed on the device. If each side described its own scenario, the two
 * descriptions could drift and the comparison would quietly stop meaning
 * anything -- a parallel copy of state that has stopped being updated looks
 * exactly like state. So both sides call this.
 *
 * Caller supplies a reset arena. Returns the sim hash after `ticks`. */
/* The determinism scenario, hashed. `parts` must hold WORLD_HASH_PARTS and is
 * filled with the world's PER-ARRAY hashes -- diagnostic, and required rather
 * than optional so that both halves of `make check-device` print the same
 * thing without anyone remembering to ask for it. */
uint32_t scenario_hash(uint32_t seed, int ticks, uint32_t *parts);

/* Roster state of the run scenario_hash just finished (the death-count
 * observable). Read AFTER scenario_hash; meaningless before any run. */
void scenario_last_roster(uint32_t *deaths, int *living);

/* THE SEED `check-device` GETS ITS DEATH COVERAGE FROM.
 *
 * The check's named observable is a death count above zero at both lengths on
 * both platforms -- a death-free length proves nothing -- and every
 * `check-device` run is seed 1234: `scenario_hash`, the bell pair and the save
 * `check-device` run is seed 1234: `scenario_hash`, the bell pair and the save
 * hash all name it. **1234 STOPPED KILLING ANYBODY AT 4,000 TICKS**, so the
 * one cross-platform instrument this project has was agreeing about a run in
 * which the death path never executed -- carry converting into hashed
 * `world->ore` at death, the `alive` fold, the death-tick ordering, none of it
 * reached.
 *
 * ADD A SEED, DO NOT MOVE 1234. Every recorded baseline
 * in this project is 1234 and the check needs A RUN CONTAINING DEATHS, not THAT run.
 * So the death coverage is ADDITIVE, exactly as `BELLHASH` and `SAVEHASH` are.
 *
 * 1234 IS NOT "A SAFER WORLD". It is a world where nothing is happening: the
 * explore action for the leader to direct the colony to go find things was
 * not yet built. The colony was not
 * surviving because the water got gentler; it was surviving because it barely
 * goes anywhere.
 *
 * NINETY-NINE AND NOT SEVEN, AND THE CHOICE IS MEASURED. Deaths at 4,000 /
 * 20,000 ticks: seed 99 gives 4 / 6 with survivors at both lengths; seed 7
 * gives 7 / 7, which is a FULL WIPE BY 4,000 -- so its longer length compares
 * a dead colony against a dead colony and adds only tide. That is the
 * two-lengths-agree-because-nothing-is-happening failure, one step worse.
 *
 * IT LIVES IN THIS HEADER BECAUSE THE TWO HALVES MUST NOT DISAGREE.
 * `tools/simhash.c` and `main.c`'s `run_simhash` are compared as TEXT, and a
 * line added to one and not the other has already produced a spurious
 * DIVERGENCE at both tick counts. A seed literal written twice is that trap
 * with no error message.
 *
 * FALSIFIED BY: this seed ceasing to drown at either length, which is the same
 * failure it exists to catch and is why `check-device` ASSERTS the count rather
 * than printing it. */
#define SCENARIO_DEATH_SEED 99u

/* Event histogram for the aggregate test. Fills counts[] by
 * event type and returns the total.
 *
 * Run at two lengths, not one: a rule can look balanced on a short run and
 * skew on a long one, and the failure mode being guarded against is one that
 * appears at scale. If the two lengths disagree, that is a finding about the
 * rule rather than about either run. */
uint32_t scenario_events(uint32_t seed, int ticks, uint32_t *counts, int n_counts);

/* THE STANDING SCENARIO'S OPENING STATE, exposed for the device's
 * --standing viewing mode: the same first-80-veins designation and the
 * same highest-ground stockpile the measured runs use, one body each so
 * the watched colony and the measured colony cannot drift. The
 * scenario's later designation WAVES are not included -- a long watch is
 * a close cousin of the measured run, not it exactly. */
int  scenario_standing_designate(world_t *world, sim_t *sim);
/* THE FIXTURE'S PREMISE IS IN THE SIGNATURE. The roster's positions go in,
 * the number of pawns that can reach a stockpile tile comes out, and `tiles`
 * (may be NULL) receives how many were placed. A caller that discards the
 * return is asserting the premise without checking it. */
int  scenario_standing_stockpile(world_t *world, const sim_t *sim, int *tiles);

/* OBSERVATION OF A RUN, for sizing work against the budgets it competes for.
 *
 * `idle_hist[k]` counts TICKS in which exactly k living pawns held no job, so
 * the array is a distribution over ticks rather than a count of pawns. That
 * distinction matters: a rate authored against a mean would be authored
 * against a number no tick ever exhibits.
 *
 * Collected by the same scenario_run() the hash and the histogram use --
 * passing NULL collects nothing. A second copy of the scenario is the one
 * thing this file exists to prevent. */
typedef struct {
    /* WHAT SPAWN PLACEMENT DID, carried out of worldgen so an
     * assertion about where the colony starts has counts beside it. On a site
     * whose band count is below `TW_SPAWN_BAND` the intended band does not
     * exist, and "the colony spawns above the ceiling" fills in the same answer
     * whether that is because it did or because it could not be asked. */
    uint16_t spawn_fallbacks;    /* pawns that did not get TW_SPAWN_BAND */
    uint16_t spawn_lowest_band;  /* lowest band any pawn was placed on */
    uint16_t spawn_unplaced;     /* pawns no band could take at all */
    /* WHAT THE STOCKPILE FIXTURE SUPPLIED. The chain rows are asked
     * GIVEN a stockpile the colony can use; these are the counts that show
     * whether one was given. Zero tiles, or fewer pawns than the roster, and
     * a chain failure below is the fixture's, not the chain's. */
    uint16_t stock_tiles;        /* stockpile tiles the fixture placed */
    uint16_t stock_reach_pawns;  /* living pawns that can reach one of them */
    uint32_t path_overflow;   /* SIM_PATH_CAP refusals, cumulative */
    uint32_t contention;
    uint32_t blocked;
    uint32_t reopened;
    uint32_t ticks_observed;
    uint32_t ticks_with_idle; /* at least one living pawn holding no job */
    uint32_t idle_hist[SIM_MAX_PAWNS + 1];
    /* Transitions INTO idle -- a pawn that held a job last tick and holds none
     * now. The sim decides once per idle transition, so this is the
     * denominator a firing rate is authored against; idle pawn-ticks is the
     * denominator for a per-tick rule, which is a different mechanism. */
    uint32_t idle_entries;
    uint32_t path_calls;      /* A* invocations, the SIM_PATH_CAP consumer */
    /* WALKS, MEASURED END TO END rather than derived from path length x
     * SIM_MOVE_TICKS. The two differ: a walk can be interrupted by the job
     * being blocked, by the pawn losing the job, or by a re-path, and the
     * derived figure would count none of that. `walk_len_total` is kept beside
     * `walk_ticks_total` so the measured cost can be compared against what the
     * cadence alone predicts. */
    uint32_t walks;            /* walks that ran to completion */
    uint32_t walk_ticks_total; /* ticks spent with a path in hand */
    uint32_t walk_ticks_max;
    uint32_t walk_len_total;   /* path length at the moment each walk began */
    uint32_t idle_picks;       /* relocations the supplier actually chose */
    /* HAULING OBSERVABLES. A run where `stockpiled` is zero has not
     * exercised hauling at all, and every other number would look the same. */
    uint32_t stockpiled;        /* ore resting in stockpiles at run end */
    uint32_t haul_pickups;
    uint32_t haul_deposits;
    /* THE DESTINATION SET IS NOT STATIC. Ore tiles appear as mining drops
     * piles and vanish as hauling collects them, so its size is a function of
     * where the run is rather than of the map. */
    uint32_t places_min;
    uint32_t places_max;
    uint32_t places_sum;   /* divide by ticks_observed for the mean */
    /* S's TWO CLASSES AS THE FOLD SAW THEM.
     *
     * `places_*` above is the PER-TICK series and still counts places only;
     * its meaning is unchanged. These are
     * sampled at each `sim_places_capture`, so they describe S on the ticks a
     * pawn actually idled, which is where |S| means anything. Divide
     * `s_frontier_sum` by `s_captures` for the mean. */
    uint32_t s_places_min;
    uint32_t s_places_max;
    uint32_t s_frontier_min;
    uint32_t s_frontier_max;
    uint32_t s_frontier_sum;
    uint32_t s_captures;
    uint32_t haul_waiting_ticks;/* pawn-ticks spent stranded by a full stockpile */
    uint32_t carried_at_end;    /* ore still in hands when the run stopped */
    uint32_t idle_walks_dropped; /* walks thrown away by a job arriving */
    /* THE FOLD'S OWN OBSERVABLES. `folds` is the structural
     * count -- invocations against 140,000 pawn-ticks. `folds_empty` says
     * a fold with no history to read returns the default, and a run
     * where the two are equal has not exercised the fold at all. */
    uint32_t idle_folds;
    uint32_t idle_folds_empty;
    /* THE ROSTER'S OCCUPANCY AT RUN END. Seven pawns on four tiles and seven
     * pawns on seven tiles look identical in a photograph and identical in
     * every count the harness had before this. It answers "are they all in
     * one place" without anyone reading a screen. */
    uint32_t roster_alive;
    uint32_t roster_tiles_distinct;
    /* THE TIE-BREAK, counted rather than looked for. */
    uint32_t idle_ties;
    uint32_t idle_dest_n;
    uint32_t idle_dest_distinct;
    uint16_t idle_dest[32];   /* the distinct destinations themselves */
    /* DETERMINISM AND HISTORY SENSITIVITY. Both checks against ONE captured set S.
     *
     * (a) DETERMINISM -- the same pawn's fold, evaluated twice against S,
     *     returns the identical tile. `c5_deterministic` of `c5_evaluated`.
     * (b) HISTORY SENSITIVITY -- two pawns with DIFFERENT histories, folded
     *     against the same S, return different tiles. Recorded as a fraction
     *     over pairs, NOT gated: nothing authors how often two histories should diverge.
     *     output and nothing authors how often two histories should diverge.
     *
     * `c5_pairs_diff_history` IS THE OBSERVABLE FOR (b). If it is zero, every
     * idle pawn had the same history, and (b) fills in the same answer
     * whether the fold reads history or not -- the check is then NOT met,
     * however good the other numbers look. */
    /* S's SIZE, AS TWO COUNTS SINCE FOG. The recorded 12-69 was PLACES ONLY.
     * With the frontier in S it must be reported as TWO COUNTS from here on, or
     * it silently becomes a different measurement wearing the old name.
     *
     * `c5_set_size` IS THE TOTAL and its meaning CHANGED when the frontier
     * joined S -- it is no longer comparable to the recorded 12-69. The
     * places-only figure is `c5_set_places`, and that is the one that
     * continues the old series. */
    uint32_t c5_set_size;
    uint32_t c5_set_places;
    uint32_t c5_set_frontier;
    uint32_t c5_evaluated;
    uint32_t c5_deterministic;
    uint32_t c5_empty_history;
    uint32_t c5_pairs_total;
    uint32_t c5_pairs_diff_history;
    uint32_t c5_pairs_diff_tile;
    /* `c6_writes` MUST be zero; `c6_checks` says a run
     * where it is zero never called disposition and the zero above means
     * nothing. */
    uint32_t c6_checks;
    uint32_t c6_writes;
    /* The whole profile, not just a total. Each system has a declared ms
     * budget, so a tool reporting only `us_total` could not inform
     * one. Carried as the struct rather than as picked fields because
     * `us_move` CONTAINS `us_path` and `us_conn` -- they are not
     * peers, and a caller that only received two of them would be one
     * subtraction away from double-counting. */
    sim_profile_t prof;
    /* Mining log, copied out for analysis. See sim.h -- not hashed. */
    uint16_t mine_stand[SIM_MINE_LOG];
    uint16_t mine_tile[SIM_MINE_LOG];
    uint8_t  mine_pawn[SIM_MINE_LOG];
    uint8_t  mine_yield[SIM_MINE_LOG];
    uint32_t mine_tick[SIM_MINE_LOG];  /* tick each dig completed on */
    /* THE TIDE'S OBSERVABLES. A run where `wet_peak` is zero has not
     * exercised the tide AT ALL, and every other number here would look
     * identical -- the waterline would have moved, the sweeps would have
     * counted, and no water would have arrived anywhere.
     *
     * `wet_end` is not a substitute: a falling tide drains, so a run that
     * flooded and receded ends at zero exactly like one that never flooded.
     * The peak is the observable; the end is a fact about where the clock
     * stopped. */
    uint32_t wet_peak;
    /* THE VEIN QUANTITY. `wet_vein_peak` is how many
     * K_VEIN tiles are under water at high tide -- the premise that the
     * ore is in the ground the tide uncovers, as a count. `wet_wall_peak` is
     * the control: water standing on SOLID ROCK means the front is spreading
     * through walls, which would mean a sealed low room does not stay dry and
     * the tide's whole reachability claim is not in the game. */
    uint32_t wet_vein_peak;
    /* THE WATERLINE AT THE MOMENT OF THE PEAK. If the flood completes, the
     * most water is on the map at the highest waterline the tide reaches. A
     * peak recorded at a LOWER waterline than the ceiling means the sweeps
     * above it added nothing, which is a fact about the front rather than
     * about the map. */
    uint32_t wet_peak_waterline;
    /* ORE GROUND, NOT ORE. Counted against the veins worldgen placed, not
     * against the tiles still holding ore when the water arrives.
     *
     * The premise is that the ore is in the ground the tide uncovers --
     * a claim about WHERE THE ORE IS, which is a property of the site. A
     * count of `kind == K_VEIN && wet` measures something else: a RACE
     * between the tide's clock and the colony's digging, because mining
     * turns a vein into floor and the tile stops being counted. */
    uint32_t wet_oreground_peak;
    /* ORE GROUND THE TIDE NEVER EXPOSES. The observable the varying low-water
     * mark exists to produce, and the one that says whether it produces it.
     *
     * A tile counted here was under water at EVERY tick of the run -- so the
     * colony could never have mined it, whatever else it did. Before the
     * varying floor this was ZERO at every seed, measured, which is why the
     * tide gated nothing. */
    uint32_t oreground_never_dry;
    /* WHEN THE COLONY'S WORK ACTUALLY ENDS -- two readings, because "out of
     * work" has two meanings and neither is the mining span.
     *
     * Mining stops early; the colony then spends the
     * remaining ticks moving ore that already existed, so hauling
     * outlives digging and nobody has measured by how much. Every ratio
     * argument against the tide cycle has divided by the mining span while
     * calling it the colony's life.
     *
     * `last_stockpile_tick` -- the last tick ore arrived at a stockpile.
     * `last_job_tick`       -- the last tick any living pawn held a job.
     *
     * BOTH ARE LOWER BOUNDS IF THEY EQUAL THE RUN LENGTH. A value at the cap
     * means the run truncated the measurement, which is this morning's ~4000
     * defect exactly: a number bounded by the instrument, reported as a
     * value. */
    uint32_t last_stockpile_tick;
    uint32_t last_job_tick;
    /* THE STRANDED HAULER, and it has never been observed -- only reasoned
     * from. Two quantities, because they are different claims and only the
     * second is the stranding claim.
     *
     * `pawn_ticks_wet` -- pawn-ticks spent standing on submerged ground.
     * Says pawns are where the water is. Includes a pawn who WALKED INTO
     * water, which is not being stranded.
     *
     * `water_reached_pawn` -- ticks where a pawn DID NOT MOVE and the tile it
     * was standing on went dry -> wet under it. **The water arrived where a
     * pawn was standing.** That is the claim.
     *
     * Both are needed: the first without the second means pawns go into water
     * deliberately and nothing is stranding them. */
    uint32_t pawn_ticks_wet;
    uint32_t water_reached_pawn;
    /* THE SUBMERSION QUANTITIES, off ONE submersion history.
     *
     * The `(tile, tick_submerged)` dump. The inversion count
     * joins it against `band`; the mining-order check joins it against
     * `mine_tick`. One instrument, several checks -- rather than several tools
     * that would each have to agree about what "submerged" means. */
    uint32_t c2_spread_ticks;      /* widest first->last within ONE band step */
    uint32_t c2_order_violations;  /* submerged with no wet/sea 4-neighbour */
    uint32_t c2_tiles;             /* tiles that ever submerged */
    /* THE INVERSION COUNT, IN TILES.
     *
     * A tile is INVERTED if it submerged and some HIGHER-band tile submerged
     * STRICTLY EARLIER. Strict: the front claims many tiles in one tick, so a
     * tie carries no order information, and `>` against `>=` moves this number
     * with nothing else in the tree to flag it.
     *
     * NOT COMPARABLE TO THE BAND-PAIR COUNT IT REPLACES. That capped at 120
     * (16 choose 2); this is bounded by WORLD_CELLS. The retired figures were
     * 7/7/11 -- recorded with their unit rather than deleted.
     *
     * TRAP: THE CEILING IS A LEVER ON THIS COUNT, which is new with the
     * tile unit. The highest band that submerges has nothing above it, so it
     * can contain no inversion by construction and the count concentrates in
     * the lower bands. Raising the site's spring high mechanically raises it --
     * a threshold drawn from the output arriving through a change of unit. */
    uint32_t c3_inverted_tiles;
    /* THE SENTINEL GUARD. `g_sub_tick` is 0-means-never, and tick 0 is a real
     * tick, so a tile submerging at tick 0 would be indistinguishable from one
     * that never submerged. This counts non-sea tiles that go wet while
     * `sim->tick` is 0. IT IS EXPECTED TO BE ZERO -- the tide's first band
     * step cannot land before the first derived step interval (
     * `site_band_step_ticks`, 375 ticks on a spring rise) -- and it is
     * counted rather than reasoned about because the whole inversion count
     * rests on it. */
    uint32_t c3_tick0_submersions;
    uint32_t c3_never_submerged;   /* c3's blind spot, counted beside it */
    /* WITHHELD LOW GROUND. REPORTED BESIDE THE INVERSION
     * COUNT AND NEVER ADDED TO IT.
     *
     * A tile is WITHHELD if it NEVER submerged and some tile of STRICTLY
     * HIGHER band DID. Two questions -- how much ground floods out of order,
     * and how much never floods at all -- and one number for each. The count
     * and its blind spot point the same direction, and the
     * strongest case is the one the inversion count cannot register.
     *
     * NO CEILING CONSTANT APPEARS, which is the point of defining it as the
     * MIRROR of an inversion rather than as "below the ceiling". A band-9 tile
     * that never floods is excluded automatically, because nothing above band
     * 9 floods either. A band-3 tile that never floods while bands 4, 5 and 6
     * do is counted. The ceiling still influences the number and nobody can
     * tune the filter.
     *
     * IT REUSES `earliest_above` EXACTLY: withheld iff `sub_tick == 0` and
     * `earliest_above[band] != UINT32_MAX`. K_SEA excluded, for the reason
     * `c3_never_submerged` excludes it -- sea is never wet rather than
     * recording a sentinel.
     *
     * NOT `c3_never_submerged`, WHICH MEANS SOMETHING ELSE: that is every
     * non-sea tile that never went under, INCLUDING everything above the
     * ceiling, and it is four thousand-odd. The two must not be confusable.
     *
     * TRAP: NEITHER COUNT IS A SOURCE FOR `TIDE_ORDER_INVERSIONS_MIN`. A
     * second unset-threshold-adjacent number makes it easier to eventually
     * pick a bar something clears.
     *
     * `_ore` is the subset on ore ground, and it is a RECONCILIATION THAT CAN
     * FAIL: it must equal the never-wet ore figures, 8 / 12 / 9. It
     * checks the COUNT and not the attribution -- the "rock-enclosed" label
     * those figures carried was falsified by a discriminating
     * control, and the composition is zero rock, all ridge. */
    uint32_t c3_withheld;
    uint32_t c3_withheld_ore;
    /* WHAT THE COLONY HAS SEEN, counted THROUGH the seam.
     *
     * `vis_seen` with TW_VIEWER_COLONY, never a read of the bitmap: the handle
     * is opaque, so this is the enforcement working rather than a convention.
     *
     * START is taken before the tick loop and END after it, because the
     * check is three clauses about CHANGE -- far below WORLD_CELLS at the start,
     * grown after pawns move, and the tide-exposed-unseen clause that matters
     * most. Two counts at one moment cannot express any of that.
     *
     * `_low` is the subset at `band <= worldgen_vein_band(world)` -- ore ground.
     * Growth confined to high ground is not the colony reaching the ore.
     *
     * IT READ `TW_VEIN_BAND` AND THAT STOPPED BEING THE ORE
     * BAND. The band it actually filtered at is now carried on the observation
     * as `vis_low_band`, because the only reader of these counts prints a
     * label for them and had no world to ask -- so it printed the constant and
     * the count no longer meant what the label said. A COUNT AND ITS
     * DENOMINATOR-DEFINING BAND TRAVEL TOGETHER OR THE LABEL DRIFTS OFF THE
     * NUMBER. */
    uint32_t vis_start_n;
    uint32_t vis_end_n;
    uint32_t vis_start_low_n;
    uint32_t vis_end_low_n;
    uint16_t vis_low_band;       /* the band `_low` was counted at or below */
    /* THE TIDE-EXPOSED-UNSEEN CLAUSE -- THE WHOLE OF IT.
     *
     * Tiles the TIDE has exposed -- ever submerged, now dry -- that no pawn
     * has reached, so they are still not visible. Under the OLD
     * exposed-means-known rule this is ZERO by construction, which is the
     * check's stated reachable failure.
     *
     * THE NON-ZERO IS LOAD-BEARING and is not a formality: zero means the case
     * never arose, and the tide exposes roughly what pawns can reach,
     * so the two overlap almost everywhere. A check satisfied by the rule
     * it replaced is not satisfied. */
    uint32_t vis_tide_exposed_unseen;
    uint32_t c6_digs_while_moving;
    uint32_t c6_digs_on_submerged;
    /* THE LIVE FRONT'S PEAK LENGTH. Measured because a schema decision turns
     * on it: persisting the front costs whatever this is, and the claim is
     * that dirty area scales with PERIMETER rather than area. That is a claim
     * about this number and it has never been measured. */
    uint32_t candidate_peak;
    /* A WALLED LOW POCKET STAYS DRY. Zero on all of these
     * means the pocket was never built, which is not a pass. */
    uint32_t pocket_tiles;        /* interior tiles constructed */
    uint32_t pocket_reach_pre;    /* (a) reachable from open water BEFORE any
                                   * tide runs. MUST BE ZERO. Non-zero means
                                   * the wall leaks and (b) proves nothing */
    uint32_t pocket_wet_peak;     /* (b) pocket tiles ever submerged. MUST BE
                                   * ZERO */
    uint32_t dry_below_line_peak; /* (b) dry tiles below the waterline at the
                                   * moment of most water. MUST BE NON-ZERO */
    /* THE TWO FAILURE MODES OF THE VEIN CHECK, SEPARATED, because they have
     * different fixes and a single zero cannot tell them apart.
     *
     * `vein_below_ceiling` is how many veins sit low enough that the tide's
     * ceiling COULD cover them. If it is zero, the range constant is what is
     * wrong. If it is large while `wet_vein_peak` is zero, elevation is fine
     * and the water cannot REACH them -- enclosure, which is a fact about the
     * generator and not about any constant. */
    uint32_t vein_below_ceiling;
    uint32_t wet_wall_peak;
    uint32_t wet_end;
    uint32_t tide_sweeps;
    uint32_t tide_waterline_end;
    uint32_t conn_rebuilds;   /* conn_rebuild_count() at run end, all causes */
    /* THE INIT TERM, MEASURED RATHER THAN DERIVED.
     *
     * `conn_rebuild_count()` sampled immediately BEFORE the tick loop, so it
     * is whatever setup actually did rather than a number a reader works out
     * from call sites. It is not constant across variants: `scenario.c` calls
     * `conn_rebuild` unconditionally at setup and AGAIN inside the
     * `g_wall_pocket` branch, so it is 1 normally and 2 in the
     * pocket world.
     *
     * IT EXISTS BECAUSE IT WAS THE FREE TERM. The readout used to print
     * `total = sweeps + digs + init` with `init` as an unevaluated WORD, so
     * every discrepancy in the equality was absorbed into it and a
     * failing run and a passing run printed the same shape. An equality whose
     * residual is spelled rather than computed is not an equality. */
    uint32_t conn_rebuilds_init;
    uint32_t mine_n;
    uint32_t mine_dropped;
    int      pawn_n;
    /* THE TWO DEATH INSTRUMENTS, re-based when drowning became
     * depth-and-entrapment. `deaths` is the sim's own counter, copied
     * out.
     * out. `drownings_observed` is the OBSERVER's count of pawns it saw
     * submerged -- depth >= SIM_WATER_BLOCK_DEPTH -- for SIM_DROWN_TICKS
     * consecutive ticks, from its own run counters, reading none of sim.c's
     * drowning state. Under depth-and-entrapment these two must agree; a
     * divergence is a defect in one instrument, not a unit mismatch -- the
     * band-pairs lesson, built in rather than remembered.
     *
     * `first_submersions` KEEPS ITS OLD MEANING -- each pawn once, on first
     * contact with any wet ground -- and STOPS being the reconciling half:
     * contact no longer kills, so deaths <= first_submersions is the only
     * relation it still owes, and it stays measured because exposure
     * without death is the quantity the escape behaviour exists to
     * produce. */
    uint32_t deaths;
    uint32_t first_submersions;
    uint32_t drownings_observed;
    /* THE MODEL DISCRIMINATOR: pawns first seen dead while the OBSERVER's
     * own submersion run was still short of SIM_DROWN_TICKS. Zero under
     * 0 by construction; under the retired contact-kills every drowned
     * pawn would land here on its first wet tick. It exists because the
     * count above cannot tell the models apart on a full wipe -- a corpse
     * stays submerged, so its observed run completes either way, and
     * deaths == drownings_observed would hold under BOTH models (the
     * agreeing counts fill in the same answer; the TIMING does not). */
    uint32_t premature_deaths;
    /* The retreat mechanism observable, copied from the sim's diagnostic: a run
     * where this is zero never exercised retreat, whatever the death
     * counts say (the wipe looks identical with retreat broken). */
    uint32_t retreats;
    /* AND THE COMMENT ABOVE IS EXACTLY WHY THIS IS BESIDE IT.
     * A run where `retreats` is zero never exercised retreat, which is true and does
     * not say WHY, and the two whys need different fixes: the water never
     * rose under a standing pawn, or it rose and no retreat followed.
     * `rose_at_feet` is the first, counted in `sim.c` where the condition is
     * evaluated. **A zero `retreats` must never be read without it.** */
    uint32_t rose_at_feet;
    /* HOW THE DEAD DIED. The retreat instinct guards only against the water
     * COMING to a standing pawn; a pawn that walks into deep water trips
     * nothing. These say which one actually kills people. */
    uint32_t drown_start_walked;
    uint32_t drown_start_still;
    /* THE DEPTH WATER FIRST ARRIVED AT, UNDER A STANDING PAWN.
     * `rose_at_feet` above cannot answer this: it sits below the drowning
     * pre-empt, which returns, so it only ever sees depth 1. */
    uint32_t first_wet_shallow;
    uint32_t first_wet_sealed;
    uint32_t drown_still_working;
    uint32_t drown_still_moving;
    uint32_t drown_still_idle;
    uint32_t drown_at_idle_dst;
    uint32_t drown_at_frontier_dst;
    uint32_t drown_dst_known;
    uint32_t drown_pre_working;
    uint32_t drown_pre_moving;
    uint32_t drown_pre_idle;
    uint32_t tick_working;
    uint32_t tick_moving;
    uint32_t tick_idle;
    uint32_t drown_pre_mine;
    uint32_t drown_pre_haul;
    uint32_t tick_mine;
    uint32_t tick_haul;
    uint32_t drown_work_still;
    uint32_t drown_work_walk;
    uint32_t tick_work_still;
    uint32_t tick_work_walk;
    uint32_t tick_job_low;
    uint32_t tick_pawn_low;
    uint32_t tick_pawn_any;
    uint32_t linger_evictions;
    uint32_t linger_evict_working;
    /* WHAT MOVED A PAWN BETWEEN RUNGS -- ITS FEET OR THE TIDE.
     *
     * THE ASYMMETRY THIS MEASURES IS A PROPERTY OF THE MODEL, NOT A DEFECT.
     * The ground varies at HEIGHT-UNIT resolution, so WALKING changes rung in
     * ~0.29 m steps. The waterline moves in whole BANDS, so when it steps,
     * every tile deepens by ~0.875 m at once. THE SAME PHYSICAL TRANSITION
     * READS DIFFERENTLY DEPENDING ON WHETHER THE PAWN MOVED.
     *
     * `rung_both` IS NOT A ROUNDING BUCKET AND MUST NOT BE FOLDED INTO EITHER
     * SIDE. When a pawn steps on the same tick the waterline moves, the cause
     * is genuinely ambiguous -- attributing it would be a number forced by
     * construction, which is the class this project has filed twice.
     *
     * `rung_ticks` IS THE DENOMINATOR AND IT IS NOT OPTIONAL. A count is not
     * a finding until something is beneath it. */
    uint32_t rung_moves;        /* transitions where the pawn's tile changed */
    uint32_t rung_water;        /* same tile, the waterline moved */
    uint32_t rung_both;         /* both on one tick -- AMBIGUOUS, kept apart */
    uint32_t rung_ticks;        /* living pawn-ticks observed */
    /* WHERE EXPLORERS GO. Filled by every `scenario_run`; the ORDER is
     * issued only by `scenario_explore`, so an unordered run reports the same
     * quantities with no order in it -- which is what makes the comparison
     * possible at all.
     *
     * DISTANCE IS MANHATTAN FROM EACH PAWN'S SPAWN TILE, stated because a
     * distance with no metric is not a measurement. Max is over pawns and
     * ticks; the mean is over pawn-ticks and is scaled by 100 to stay integral,
     * since a float here would differ across platforms and this struct is
     * compared. */
    uint32_t roam_dist_max;
    uint32_t roam_dist_mean_x100;
    uint32_t roam_seen_total;      /* tiles the colony has EVER seen */
    uint32_t roam_explore_ends;    /* denominator for the go-home rate */
    uint32_t roam_explore_homes;   /* numerator for the go-home rate */
    /* DESTINATION DEPTH, TWICE, AND THE PAIR IS THE ROW.
     * `selected` counts destinations that were blocking WHEN CHOSEN;
     * `arrived` counts pawns standing on a blocking tile they were sent to.
     * They differ when the tide closes over ground that was dry at order
     * time -- which the walkable-water work measured and which a
     * selection-only count cannot see. */
    uint32_t roam_deep_selected;
    uint32_t roam_deep_arrived;
    /* THE DENOMINATOR, AND THE DEEP COUNT IS UNREADABLE WITHOUT IT. A zero deep-selected
     * over 900 selections is "the fold avoids blocking water"; over zero
     * selections it is "no pawn was ever sent anywhere". Those are different
     * findings and the counts alone cannot separate them. */
    uint32_t roam_dest_selected;
    /* TAKE-UP, AND THE ORDERED-RUN COMPARISON CANNOT BE READ WITHOUT IT. The four
     * `explore_*` counters in `sim.h` are all END-OF-LIFE -- orders that ran
     * out of frontier, pawns that reached the leader, waits, resumes. **Not one
     * counts an order being ACCEPTED.** And `sim_explore_order` sets a flag and
     * RESETS every pawn to `EXPLORE_NONE`; nothing in that call puts a pawn
     * under orders.
     *
     * SO AN IDENTICAL ORDERED RUN HAS TWO READINGS -- pawns took the order and
     * walked where they would have anyway, or NO PAWN EVER TOOK IT -- and
     * without this counter the run cannot say which. The determinism box
     * for the observable names this exact absence and the first instrument
     * did not carry it. */
    uint32_t roam_took_order;   /* distinct pawns that ever left EXPLORE_NONE */
    /* THE CLAIM TERM'S FIRINGS OVER ITS DENOMINATOR. */
    /* DISPERSION -- MEAN PAIRWISE MANHATTAN DISTANCE BETWEEN LIVING
     * PAWNS, sampled every tick as distance-from-spawn is, scaled by 100.
     *
     * IT EXISTS TO TEST ITS OWN EXPLANATION OF A FAILURE. The distance check
     * failed with distance falling at three seeds, and the account offered
     * was "the colony spreads out, so it covers more ground while each
     * colonist walks less far" -- **a post-hoc reading generated by the data it
     * explains, which is a shape to distrust.**
     *
     * MEAN PAIRWISE AND NOT A BOUNDING BOX, CHOSEN AND STATED BEFORE THE RUN.
     * A box is set by two outliers: one pawn wandering somewhere new inflates
     * it whether or not the colony spread. Mean pairwise uses every pair, so it
     * measures whether THE COLONY is dispersed, which is what the account
     * claims. **It is also the harder of the two to move, so it is not the
     * measure most likely to agree with the account it tests.** */
    uint32_t roam_disp_mean_x100;
    /* WHY NEVER-SEEN TILES WERE NEVER SEEN. Exactly one bucket each,
     * and the three sum to `roam_never_seen`.
     *
     * BOTH PREDICATES VARY AND ARE PINNED AS CONDITIONS OF THE RESULT:
     * reachability is EVER-reachable at any tick, because the tide feeds
     * connectivity and a tile's reachability is a property of the map AT A
     * WATERLINE; and sight radius is taken AT EACH PAWN-OCCUPIED TILE, because
     * `world_sight_radius` is height-dependent and a pawn on high ground sees
     * further than one in a channel. Sampling either as though it were fixed
     * manufactures an `unexplained`. */
    uint32_t roam_never_seen;
    /* IS IT UNREACHABLE, OR IS THERE STONE ON TILES THE PAWNS CAN'T WALK ON?
     * UNREACHABLE MERGED TWO OPPOSITE
     * FINDINGS and is split. STONE is the map working as authored -- high
     * ground becomes rock by a rule with a percentage behind it. CUT OFF is
     * walkable ground the colony cannot path to, which is a design question at
     * least and a defect at worst. */
    uint32_t roam_ns_stone;         /* not walkable ground at all */
    uint32_t roam_ns_cutoff;        /* walkable, never connected */
    uint32_t roam_ns_unreachable;   /* stone + cutoff, kept for comparison */
    uint32_t roam_ns_out_of_sight;  /* could have, and nobody stood near */
    uint32_t roam_ns_unexplained;   /* reachable AND stood beside -- must be 0 */
    uint32_t roam_fold_changed;
    uint32_t roam_fold_decisions;
    /* WHAT THE EXPLORE PICKER WAS HANDED. `s_frontier_*` above is what
     * the IDLE FOLD was handed, and under an order the fold is no longer
     * reached -- so the two are different populations and are reported apart.
     * `roam_pick_captures` is the denominator: without it a zero max cannot be
     * told from a picker that never ran. */
    /* SECTORS THAT RECEIVED AN EXPLORE DESTINATION, of the sectors
     * that held reachable never-seen ground at tick 0. Bearing is taken from
     * the colony's SPAWN CENTROID, which is fixed for the run -- not from the
     * mechanism's own anchor, which drifts. A run whose `live` count is 1
     * cannot pass or fail the check and is VOID. */
    uint32_t roam_sectors_hit;
    uint32_t roam_sectors_live;
    /* THE ORIGIN ITSELF, so a consumer binning the SEEN maps by
     * bearing uses the same fixed point this run used and cannot quietly pick
     * its own. */
    uint32_t roam_org_col;
    uint32_t roam_org_row;
    uint32_t roam_pick_captures;
    uint32_t roam_pick_frontier_max;
    uint32_t roam_pick_decisions;
    uint32_t roam_pick_changed;
} scenario_obs_t;

uint32_t scenario_observe(uint32_t seed, int ticks, scenario_obs_t *out);

/* THE SAME SCENARIO WITH AN EXPLORE ORDER ISSUED ONCE, BEFORE THE FIRST
 * TICK. `scenario_observe` is the unordered control and this is the ordered
 * arm; they differ in exactly one call, which is what lets the checks
 * attribute a difference to the order. Same seed, same ticks, same everything
 * else. */
uint32_t scenario_explore(uint32_t seed, int ticks, scenario_obs_t *out);


/* THE SEEN MAP AND THE BANDS OF THE WORLD THE LAST RUN LEFT BEHIND, so a run
 * can be LOOKED AT rather than only counted. `out_seen` gets 1 per tile the
 * colony ever saw; `out_band` gets `world_band` per tile. Either may be NULL.
 *
 * IT EXISTS BECAUSE EVERY QUANTITY HERE WAS A PROXY FOR A JUDGEMENT NOBODY
 * HAS MADE, and a picture is the only instrument available while the device is
 * off. */
void scenario_last_map(uint8_t *out_seen, uint8_t *out_band);

/* WHY EACH TILE WAS NOT SEEN, PER TILE, so the split can be LOOKED
 * at rather than only counted: 0 seen, 1 unreachable, 2 out of sight,
 * 3 unexplained. Same predicates as the counts. */
void scenario_last_buckets(uint8_t *out);

/* THE POCKET SCENARIO. The standing scenario plus one constructed feature:
 * a low pocket sealed by rock.
 *
 * CONSTRUCTED, NOT GENERATED. Natural enclosure ran 0 to 132 across five
 * seeds -- a case that appears by
 * luck cannot be the basis of a check. This writes the case in.
 *
 * It goes through the SAME scenario_run as everything else. A second copy of
 * the scenario is the one thing this file exists to prevent, and a
 * check measured against a different run of the world would be measuring a
 * different world. */
uint32_t scenario_pocket(uint32_t seed, int ticks, scenario_obs_t *out);

/* THE NO-DESIGNATION VARIANT -- the standing scenario with NO mining designations,
 * so nothing but the idle fold can move a pawn. The stockpile IS still
 * designated: removing it would empty S of places and make the frontier the
 * only member, guaranteeing the result rather than testing it. */
uint32_t scenario_no_desig(uint32_t seed, int ticks, scenario_obs_t *out);

/* THE GAME AS IT LAUNCHES, UNTOUCHED -- no designations and NO STOCKPILE.
 * the registration check is computed against this, because the variant
 * above still designates a stockpile and the game on a fresh launch does not,
 * so pawns walk differently and the fog opens differently. */
uint32_t scenario_untouched(uint32_t seed, int ticks, scenario_obs_t *out);

/* THE BELL'S TARGETING, measured on a SCULPTED arena.
 *
 * TWO SCENARIOS COVER THIS AND NEITHER COVERS IT ALONE. This one
 * establishes that the targeting rule DISCRIMINATES: pawns walk PAST nearer safe
 * ground to reach a marked tile. The survival scenario below establishes that it RUNS IN THE REAL
 * GAME, on the unsculpted map after a real descent -- and it must NOT be
 * sculpted, because its number is only meaningful against the
 * 13-triggers/7-deaths baseline, which is a property of the real map.
 * A sculpted arena alone would prove targeting works in an arena.
 *
 * `arena_ok == 0` IS A FAILED RUN, NOT A RESULT. The fields beside it say
 * which setup assertion refused it. */
typedef struct {
    int arena_ok;
    /* SET ONLY WHEN THE ARENA REFUSED ITSELF. Without it, "the setup
     * assertions failed" and "the world was never built" both arrive as
     * arena_ok == 0 with every field zero -- two failures, one observation,
     * inside the harness written to prevent exactly that. Found on this
     * scenario's first run, by an all-zero report that looked like an
     * assertion failure and was an exhausted allocator. */
    int setup_failed;
    int safe_between;         /* 0 required: the plateaus are separated */
    int pawns_below_ceiling;  /* all of them: nobody starts already safe */
    int distinct_nearest;     /* >= 2: the no-refuge control can scatter */
    int nearest_west;         /* > 0: someone must walk PAST closer safety */
    int nearest_east;
    int living;
    int ended_west;
    int ended_east;
    int ended_low;
    uint32_t interrupts;
    uint32_t arrivals;
    uint32_t invalidations;
    /* MEASURED, not a threshold: the tick every living pawn was standing on
     * safe ground. The cap passed in is generous and a pass does not depend on
     * it -- choosing a duration that made the test pass would be a threshold
     * drawn from the output. */
    uint32_t ticks_used;
    /* THE DEEPEST WATER THE CORRIDOR EVER HELD, in bands.
     *
     * THE PRECONDITION FOR THE INVALIDATION CASE, AND WITHOUT IT THAT ASSERTION
     * IS VACUOUS IN BOTH DIRECTIONS. `advance_along_path` refuses a step into
     * water at `SIM_WATER_BLOCK_DEPTH` or more; if the corridor never gets that
     * deep the refusal cannot fire and "no invalidation" reports a MAP that
     * never posed the question, not a MECHANISM that failed. And if a later
     * scale change floods everything, invalidations fire for reasons unrelated
     * to the corridor and the same assertion goes green having measured nothing.
     *
     * REPORTED AS A NUMBER RATHER THAN A PASS. The corridor was once found sitting
     * one band under a waterline that reaches 3, giving depth 1 against a
     * required 2 -- invisible until this was counted. */
    uint32_t corridor_depth_max;
    /* See sim.h: attempts, not outcomes. */
    uint32_t deep_attempts;
} scenario_bell_t;

/* `stress` non-zero FORCES the two stress cases rather than waiting for
 * them: water under a pawn's feet (the retreat instinct, so recall_interrupts moves)
 * and then deep water AHEAD on dry feet (advance_along_path's refusal, so
 * recall_invalidations moves). The survival run could only observe these; if the real map
 * produced neither, they would go unexercised and two zeros beside a
 * death count would read as detail. */
int scenario_bell(uint32_t seed, int ticks, int want_refuge, int stress,
                  scenario_bell_t *out);

/* THE SURVIVAL MEASUREMENT, on the UNSCULPTED map.
 *
 * `exposed_at_ring` IS THE RUN'S LICENCE. Pawns spawn above the tide's reach
 * and only descend by working, so a bell rung before the descent saves a
 * colony that was never in danger -- seven live, nothing exercised, and the
 * predicted number arrives for none of the predicted reasons. A run with this
 * at zero is VOID, not a hit. */
typedef struct {
    int ran;
    int pawn_n;
    int living;
    int refuge_tiles;
    int exposed_at_ring;
    /* Where the exposure window ACTUALLY is, sampled every tick. Reported so
     * the ring tick can be chosen from evidence rather than moved until a
     * number appears -- picking it to maximise EXPOSURE is "after the descent
     * and before the flood"; picking it to maximise
     * SURVIVAL would be a threshold drawn from the output. */
    int peak_exposed;
    uint32_t peak_tick;
    uint8_t waterline_at_ring;
    uint32_t retreats;
    /* THE TRIGGER CONDITION BESIDE THE TRIGGER'S EFFECT. `retreats` at zero
     * cannot say whether the water never rose under a standing pawn or rose
     * and produced nothing; this is the former, counted in `sim.c` where the
     * condition is evaluated. Reported beside `retreats` so the pair is read
     * together and a zero is never read alone. */
    uint32_t rose_at_feet;
    uint32_t interrupts;
    uint32_t arrivals;
    uint32_t invalidations;
    /* `mined` at the silence and at the end -- work COMPLETING, not a
     * job being held. A held job is a state a RECALLED pawn also reaches on
     * every tenth tick, because assign_jobs is not suspended by recall. */
    int      silenced;
    uint32_t mined_at_silence;
    /* HOW MANY PAWNS WERE STILL HELD BY THE BELL AT THE SILENCE.
     *
     * ADDED BECAUSE THE SILENCE CHECK STOPPED DISCRIMINATING. It asks
     * whether silence returns the colony to work, and it read that as "mined
     * rose after the silence". The bell releases each pawn as its
     * OWN ground clears, so by the silence the colony can already have finished
     * everything -- measured, and it does: mined at silence went 123 -> 142
     * while the end total stayed 142. The same work, done earlier.
     *
     * SO "NO WORK AFTER THE SILENCE" NOW FILLS IN THE SAME ANSWER whether the
     * colony returned to work or had nothing left to return to: a check that
     * was correct when it was written.
     *
     * This is the observable that would be ABSENT if the case were never
     * reached: if nobody was still held, the silence had nothing to release and
     * the run does not test the silence at all. */
    uint32_t held_at_silence;
    /* THE FULL SIMULATION HASH AT THE END OF THE RUN — the cross-platform
     * observable for the bell itself.
     *
     * WHY IT EXISTS. `check-device` is the project's ONLY cross-platform
     * instrument — `make check` structurally cannot compare platforms — and its
     * scenario RINGS NO BELL. So `recall_band` is UNSET
     * throughout, the tide-direction test never fires, no band is ever captured
     * or compared, and what the two machines agree about is THE ABSENCE OF THE
     * FEATURE. Every line of the differential-release code was unexercised on the device.
     *
     * ADDED HERE RATHER THAN BY RINGING THE BELL IN `scenario_run`, and that is
     * the careful half: `scenario_run` is shared by `scenario_hash`,
     * `scenario_observe` and the death-count observables. Changing it moves a
     * baseline several checks are recorded against, to cover one feature.
     * **This is ADDITIVE — the existing determinism values do not move.** */
    uint32_t end_hash;
    /* HOW MANY DISTINCT REAL BANDS WERE CAPTURED — the coverage number for the
     * per-pawn release itself.
     *
     * `held` says the bell was holding someone. `distinct` says whether it was
     * holding them at DIFFERENT HEIGHTS, which is the only condition under which
     * the differential release — high ground first, the flats last — does
     * anything observable at all. Measured: this scenario captures band 5 for
     * all seven pawns, so `recall_low_band`'s minimum search and the staggered
     * return are NOT exercised by it.
     *
     * PRINTED RATHER THAN ASSERTED. It is a coverage figure, not a pass line:
     * nothing rules what it should be, and gating on it would be inventing a
     * threshold. It exists so the gap is visible in the output instead of in
     * someone's memory of a measurement. */
    uint32_t distinct_bands;
    /* THE TICK THE BELL WENT OFF BY ITSELF, or 0 if it never did.
     *
     * WHY IT EXISTS: BELLHASH silenced the bell EXPLICITLY at 1600, so a bell
     * that CANNOT self-stop produced an identical hash to one that stops
     * correctly -- nothing downstream of the stop was measured. That is the same
     * blind spot that let a missing stop go unimplemented for a day, one level on, and in
     * the instrument built to catch it. */
    uint32_t stopped_tick;
     /* THE SECOND PRECONDITION. MEASURED AT
      * RUN END: designated tiles still standing and not submerged, and how
      * many of those a living colonist could actually WALK to.
      *
      * WORKABLE MEANS A WALK, NOT `conn_reachable`. A flood fill over
      * `world_is_walkable` from a living pawn, counting a designated tile when
      * a tile in the reached set is 4-adjacent to it -- BECAUSE A MINER STANDS
      * BESIDE THE VEIN RATHER THAN ON IT. `conn_reachable` was tried and
      * returned ZERO in a run that was successfully mining those very tiles;
      * it answers a different question here and must not be substituted. */
     uint32_t dry_desig_end;
     uint32_t workable_end;
    uint32_t mined_end;
} scenario_survival_t;

/* `spread` = 0 designates the first 80 veins by index -- THE RUN THE RECORDED NUMBERS ARE
 * RECORDED AGAINST, and it must not change. `spread` = 1 round-robins the
 * designations across bands so the DIFFERENTIAL release has something to
 * differentiate; only `check-device`'s BELLHASH passes 1. */
int scenario_bell_survival(uint32_t seed, int ring_tick, int silence_tick,
                           int ticks, scenario_survival_t *out, int spread);

/* THE SAVE FILE ITSELF, HASHED, so `check-device` compares the FILE
 * and not only the state restored from it.
 *
 * WHY THE POST-LOAD HASH IS NOT ENOUGH. Host and device could write
 * BYTE-DIFFERENT files that both load to the same state, and a check that asks
 * only "is the same state restored" reports AGREE on a format the other
 * machine cannot read. Padding, field order and endianness are exactly where
 * that bites, and the save is the one artefact this project has that outlives
 * the run and crosses machines.
 *
 * ADDITIVE, NOT A RE-BASELINE -- BELLHASH's rule applied
 * again. `scenario_run` is shared by `scenario_hash`, `scenario_observe` and
 * the death observables; saving inside it would move a baseline several
 * checks are recorded against in order to cover one feature. This is a
 * SECOND scenario printing a SECOND value, and SIMHASH does not move.
 *
 * THE PRECONDITION FIELDS ARE NOT DECORATION, and this is BELLHASH's `held`
 * argument word for word. A SAVE FILE HASHES IDENTICALLY ON BOTH MACHINES
 * WHETHER OR NOT IT CONTAINS A COLONY -- the schema-8 fixtures agree across
 * platforms perfectly and have no colony block in them at all. So a file hash
 * with no precondition reports AGREE about the one thing the save added without
 * exercising it. If `holding` and `carrying` print zero the comparison
 * is worthless and BOTH PLATFORMS SAY SO, rather than someone inferring
 * it afterwards.
 *
 * The file is written to `path` and REMOVED before returning: this runs on the
 * device beside a real save, and a determinism check must not leave anything
 * behind or touch the player's file. */
typedef struct {
    uint32_t file_hash;    /* FNV over every byte on disk, header included */
    uint32_t file_bytes;
    int      pawn_n;       /* the roster the file claims */
    int      holding;      /* alive AND holding a job -- the precondition */
    int      carrying;     /* alive AND carrying ore -- the second one */
    /* THE TICK THE FILE WAS WRITTEN AT, derived from the sim rather than
     * chosen. Both platforms must reach the same one, so a divergence in WHEN
     * the state arrives is visible before the hashes are compared. */
    uint32_t saved_at;
    int      stock_reach;  /* pawns the fixture's stockpile was reachable by */
} scenario_savefile_t;

int scenario_save_hash(uint32_t seed, int ticks, const char *path,
                       scenario_savefile_t *out);

/* THE WORLD AS THE RUN LEFT IT, read-only, for measurement.
 *
 * A run's END STATE is not reconstructible from worldgen -- mining rewrote the
 * terrain and hauling moved the ore -- so a question about a worked map cannot
 * be asked without it. Const because nothing outside is entitled to change it;
 * the scenario owns its world. */
const world_t *scenario_world(void);


/* THE FIRST TIDE SLICE, headless: seed's world, a leader, three strangers
 * rallied and the rest left milling, trees and rock designated, the leader
 * set to work, a stockpile, and a camp placed near him that the colony
 * supplies and builds. It exists so the determinism check (ARM vs x86)
 * exercises the slice's code, which the standing scenario never reaches. */
typedef struct {
    int      rallied;     /* strangers who joined */
    int      camp_state;  /* CAMP_* at the end */
    uint32_t have_wood;   /* delivered to the camp */
    uint32_t have_stone;
    uint32_t have_clay;
    uint32_t have_reed;
    uint32_t felled;      /* stumps on the map */
    uint32_t mined;       /* sim->mined */
    uint32_t pits;        /* dug clay beds */
    uint32_t cut;         /* reed stubble */
    uint32_t sea_lost;    /* items the sea took, all kinds */
    uint32_t strand;      /* tiles marked strand */
    uint32_t way_home;    /* SEV_WAY_HOME_CLOSING told */
    int      living;
    /* Chunk A: the needs, food and the hearth. */
    /* THE MOST EVER STANDING AT ONCE, NOT THE COUNT AT THE END.
     * These read "raked" and "gathered", which are ACTS, and they held the
     * number of beds in the raked STATE when the run stopped -- a state that
     * regrows (`SIM_COCKLE_REGROW`). So a longer run reported FEWER rakings,
     * and the qa case reading them as evidence that food work happened went
     * 5 -> 0 when night made the run longer. Sampled every
     * `SLICE_PROP_EVERY` ticks and at the end, keeping the maximum: a run in
     * which nothing was ever raked still reads zero, and one in which
     * everything regrew no longer does. */
    uint32_t raked;       /* the most raked cockle beds the map ever held */
    uint32_t gathered;    /* ... and gathered samphire patches */
    uint32_t need_low;    /* SEV_NEED_LOW told */
    uint32_t need_died;   /* SEV_DIED_OF_NEED told */
    uint32_t fed_min;     /* the lowest hunger any living joined pawn reached */
    uint32_t hearth;      /* the hearth's ticks of fire at the end */
    uint32_t food_stock;  /* food in stockpiles at the end */
} scenario_slice_t;

uint32_t scenario_slice_hash(uint32_t seed, int ticks, scenario_slice_t *out);

/* Prints the SIMHASH/BELLHASH/SAVEHASH/DEATHHASH report for `ticks`. Shared
 * by tools/simhash and the game's --simhash so both print identical text. */
void scenario_print_hashes(int ticks);

#endif /* TW_SIM_SCENARIO_H */
