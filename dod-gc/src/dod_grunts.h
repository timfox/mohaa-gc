/* Grunts: cheap fodder for co-op (players against bots) matches. Engine-independent so the rules can be host-tested;
 * the game DLL side is dod_grunt.cpp.
 *
 * A grunt is the opposite of a bot. A bot is a fake client (a client slot, about five edicts for its weapons, a nav
 * graph, objectives, call-outs, stuck escapes). A grunt is one prop edict wearing a team's player body plus one row
 * of plain arrays here: position, heading, health, a state and three timers. No path graph, no objectives, no
 * call-outs, no weapons. It wanders, or runs forward, and when a player of the other side is in plain sight it stops
 * and shoots with a hit chance that falls off with distance. It is opt-in (dod_grunts, default 0) and sits beside the
 * bots: the bot system is not touched.
 *
 * Cost control is part of the design. Perception (one line trace per look) is staggered: each grunt looks about 3
 * times a second and a frame never runs more than DOD_GRUNT_SENSE_BUDGET looks. Movement is plain arithmetic every
 * frame, checked against the world by one hull trace per grunt every DOD_GRUNT_MOVE_CHECK seconds, staggered by slot.
 * DodGruntStats counts looks, traces, shots and the rest so the load can be read back. */
#ifndef DODGC_DOD_GRUNTS_H
#define DODGC_DOD_GRUNTS_H

#include "dod_game.h"

#ifdef __cplusplus
extern "C" {
#endif

/* pool size; one edict each, so also the most edicts they can take. 56: MOHAA's m2l2a places 51 soldiers and m1l1
 * 54, all named by their scripts, so a 48-slot pool left some waiting. A row is under 100 bytes and the grunt edicts
 * come out of the static edict table (m2l2a used 372 of 460 with 48), so 8 more cost about 0.8 KB of BSS. Immune,
 * turnspeed and noticescale took the row from 106 to 113 bytes (392 bytes of BSS for the pool). */
#define DOD_GRUNT_MAX 56
#define DOD_GRUNT_EDICT_RESERVE 24	/* edicts always left free for players, gibs, grenades, temp entities */
#define DOD_GRUNT_SENSE_BUDGET 4	/* line-of-sight looks per frame, all grunts together */
#define DOD_GRUNT_SENSE_INTERVAL 0.35f	/* seconds between one grunt's looks (jittered +-25%) */
#define DOD_GRUNT_MOVE_CHECK 0.15f	/* seconds between one grunt's collision checks */
#define DOD_GRUNT_SIGHT 1800.0f		/* units a grunt notices a player from */
#define DOD_GRUNT_WALK 90.0f		/* units per second */
#define DOD_GRUNT_RUN 190.0f
#define DOD_GRUNT_HEALTH 40
#define DOD_GRUNT_RESPAWN 10.0f		/* seconds a dead grunt lies there before a fresh one comes in */
#define DOD_GRUNT_CLOSE 220.0f		/* a rushing grunt stops this near its target and fights */

typedef enum {
	DOD_GRUNT_FREE = 0,	/* slot unused */
	DOD_GRUNT_DEAD,
	DOD_GRUNT_WANDER,	/* walks a heading, turns now and then */
	DOD_GRUNT_ADVANCE,	/* runs: at the seen target, else along the heading */
	DOD_GRUNT_SHOOT,	/* stands and fires at the seen target */
	DOD_GRUNT_HOLD		/* stands where a script put it; turns to its heading */
} DodGruntState;

/* Script ownership (MOHAA mission actors, see dod_mohaa.c). A scripted grunt never respawns and is never culled by the
 * dod_grunts count; the script moves it, turns it, switches its own AI off and on, and waits for its "movedone". */
enum {
	DOD_GRUNT_SCRIPTED = 1 << 0,	/* owned by a script */
	DOD_GRUNT_AI_OFF = 1 << 1,	/* ignores what it sees: no targets, no shooting, no wandering */
	DOD_GRUNT_ATTACK = 1 << 2,	/* runs at what it sees (MOHAA attackplayer) instead of holding */
	DOD_GRUNT_SOFT_ORDER = 1 << 3,	/* its move order is a patrol walk: an enemy in sight ends it */
	DOD_GRUNT_HEED_DISGUISE = 1 << 4,	/* lets a disguised player pass (MOHAA type_disguise other than "none") */
	DOD_GRUNT_TURRET = 1 << 5,	/* mans a fixed MG42: stays at the gun, watches its arc, fires in bursts */
	DOD_GRUNT_TETHERED = 1 << 6,	/* MOHAA tether: its leash centre follows an entity; outside the leash it goes back */
	DOD_GRUNT_TETHER_BACK = 1 << 7	/* a tethered soldier on its way back inside its leash */
};
/* A tethered soldier (MOHAA "tether $ent": the host re-centres its leash on the entity a few times a second) that
 * finds itself more than DOD_GRUNT_TETHER_SLACK outside its leash goes back toward the centre, walking, or running
 * when it is more than twice the radius off, until it is DOD_GRUNT_TETHER_IN of the radius from the centre. It goes
 * back even from a fight (retail's leash holds in combat), but not on a script's walk, with AI off, or on a gun. */
#define DOD_GRUNT_TETHER_SLACK 32.0f
#define DOD_GRUNT_TETHER_IN 0.6f
enum { DOD_GRUNT_ORDER_NONE = 0, DOD_GRUNT_ORDER_WALK, DOD_GRUNT_ORDER_RUN };
/* A fighting script actor runs to a cover path node (its own move, not the script's: no movedone), then fights
 * from there. */
enum { DOD_GRUNT_COVER_NONE = 0, DOD_GRUNT_COVER_MOVING, DOD_GRUNT_COVER_HELD };
#define DOD_GRUNT_GUN_NONE 255
/* MOHAA single-player difficulty (the "skill" cvar, 1 easy .. 3 hard): how often a soldier's shot hits */
float DodGrunt_CampaignHitScale(int skill);
#define DOD_GRUNT_ARRIVE 32.0f		/* a move order is done this near its point */
#define DOD_GRUNT_ORDER_STALL 4.0f	/* a move order that gets no nearer for this long arrives anyway */

typedef struct DodGruntStats {
	unsigned looks;		/* line-of-sight traces */
	unsigned move_traces;	/* collision hull traces */
	unsigned floor_traces;
	unsigned shots;
	unsigned hits;
	unsigned deaths;
	unsigned respawns;
	unsigned deferred;	/* looks that were due but pushed to a later frame by the budget */
	unsigned grenades;	/* grenades thrown */
	unsigned flees;		/* runs from a live grenade */
	unsigned shared;	/* soldiers told of an enemy by an ally (enemysharerange) */
	unsigned heard;		/* soldiers turned toward a shot they heard */
	unsigned curious;	/* soldiers that went to look where a shot came from */
} DodGruntStats;

typedef struct DodGruntPool {
	int cap;		/* slots in use, 0..DOD_GRUNT_MAX */
	float x[DOD_GRUNT_MAX], y[DOD_GRUNT_MAX], z[DOD_GRUNT_MAX];
	float yaw[DOD_GRUNT_MAX];		/* where the body faces */
	float heading[DOD_GRUNT_MAX];		/* where it walks */
	float phase[DOD_GRUNT_MAX];		/* animation frame, 0..256 */
	float next_look[DOD_GRUNT_MAX];
	float next_check[DOD_GRUNT_MAX];
	float next_fire[DOD_GRUNT_MAX];
	float turn_at[DOD_GRUNT_MAX];		/* when a wanderer picks a new heading */
	float respawn_at[DOD_GRUNT_MAX];
	float target_x[DOD_GRUNT_MAX], target_y[DOD_GRUNT_MAX];	/* last place a target was seen */
	float target_seen[DOD_GRUNT_MAX];	/* when; the memory fades after DOD_GRUNT_MEMORY seconds */
	short hp[DOD_GRUNT_MAX];
	signed char target[DOD_GRUNT_MAX];	/* entity index of the seen player, 0 none */
	unsigned char state[DOD_GRUNT_MAX];
	unsigned char team[DOD_GRUNT_MAX];
	unsigned char blocked[DOD_GRUNT_MAX];	/* the last collision check stopped it */
	unsigned char script[DOD_GRUNT_MAX];	/* DOD_GRUNT_SCRIPTED | AI_OFF | ATTACK */
	unsigned char order[DOD_GRUNT_MAX];	/* DOD_GRUNT_ORDER_* */
	unsigned char order_done[DOD_GRUNT_MAX];	/* set on arrival, cleared by DodGrunt_TakeOrderDone */
	float order_x[DOD_GRUNT_MAX], order_y[DOD_GRUNT_MAX];
	/* MOHAA actor settings (script "sight", "leash", ...); 0 keeps the grunt default. Distances in GoldSrc units. */
	short sight[DOD_GRUNT_MAX];		/* notices a player this far (default DOD_GRUNT_SIGHT) */
	short hearing[DOD_GRUNT_MAX];		/* notices a player this near in any direction (default 300) */
	short leash_r[DOD_GRUNT_MAX];		/* never steps more than this far from (leash_x, leash_y) */
	short leash_x[DOD_GRUNT_MAX], leash_y[DOD_GRUNT_MAX];
	short mindist[DOD_GRUNT_MAX];		/* backs away from a nearer enemy */
	short maxdist[DOD_GRUNT_MAX];		/* stops closing in at this range and fights */
	short share[DOD_GRUNT_MAX];		/* MOHAA enemysharerange: allies this near hear of its enemy (0 default, <0 never) */
	unsigned char fov[DOD_GRUNT_MAX];	/* field of view in degrees / 2 (0: default 140) */
	unsigned char cover[DOD_GRUNT_MAX];	/* DOD_GRUNT_COVER_*: a script actor taking or holding cover */
	unsigned char gun[DOD_GRUNT_MAX];	/* MOHAA "gun": 0 its side's rifle, DOD_GRUNT_GUN_NONE unarmed, else weapon id + 1 */
	unsigned char accuracy[DOD_GRUNT_MAX];	/* MOHAA "accuracy" 0..100 + 1 (0: the default curve) */
	unsigned char grenades[DOD_GRUNT_MAX];	/* MOHAA "ammo_grenade" + 1 (0: its side's default) */
	unsigned char immune[DOD_GRUNT_MAX];	/* MOHAA "immune": DOD_GRUNT_IMMUNE_* damage it ignores */
	unsigned char turnspeed[DOD_GRUNT_MAX];	/* MOHAA "turnspeed" / 4, degrees a second (0: DOD_GRUNT_TURN) */
	unsigned char notice[DOD_GRUNT_MAX];	/* MOHAA "noticescale" / 10 + 1, to 2540 (0: notices at once) */
	float notice_since[DOD_GRUNT_MAX];	/* when the enemy it is noticing came into sight; 0 none */
	unsigned char curious[DOD_GRUNT_MAX];	/* DOD_GRUNT_CURIOUS_*: a script soldier looking into a noise */
	float next_grenade[DOD_GRUNT_MAX];	/* no throw before this */
	float order_best[DOD_GRUNT_MAX];	/* nearest it has come to the order point */
	float order_stall_at[DOD_GRUNT_MAX];	/* when a stalled order gives up and arrives; < 0 not started. With no
						   order it times the curious state instead (no row of its own) */
	unsigned rng;
	int look_cursor;	/* where the look scheduler resumes, so no slot is starved */
	DodGruntStats stats;
} DodGruntPool;

#define DOD_GRUNT_MEMORY 4.0f

/* MOHAA "immune <kind>...": damage a scripted soldier ignores (a cutscene's cast that must not die to a stray shot).
 * The host maps its own damage types onto these; dod_mohaa.h's DOD_MOHAA_IMMUNE_* use the same values. */
enum {
	DOD_GRUNT_IMMUNE_BULLET = 1 << 0,	/* bullet, fast_bullet, shotgun, aagun, vehicle */
	DOD_GRUNT_IMMUNE_EXPLOSION = 1 << 1,	/* explosion, grenade, rocket, explodewall, landmine, flashbang */
	DOD_GRUNT_IMMUNE_FIRE = 1 << 2,		/* fire, on_fire, lava */
	DOD_GRUNT_IMMUNE_MELEE = 1 << 3,	/* bash, impact, impale, thrownobject */
	DOD_GRUNT_IMMUNE_CRUSH = 1 << 4,	/* crush, crush_every_frame */
	DOD_GRUNT_IMMUNE_FALL = 1 << 5		/* falling */
};
/* "immune" adds kinds (on 1), "removeimmune" takes them away (on 0). */
void DodGrunt_SetImmune(DodGruntPool *p, int i, int kinds, int on);
/* 1 when grunt i ignores damage of any of these kinds */
int DodGrunt_Immune(const DodGruntPool *p, int i, int kinds);

/* Turning: the body turns at DOD_GRUNT_TURN degrees a second, or its MOHAA "turnspeed". */
#define DOD_GRUNT_TURN 360.0f
float DodGrunt_TurnSpeed(const DodGruntPool *p, int i);

/* Noticing (MOHAA "noticescale", 100 the retail default; half notices twice as fast): a scripted soldier with a
 * noticescale set takes a moment to notice an enemy that comes into sight, DOD_GRUNT_NOTICE seconds at the edge of its
 * sight range down to a tenth of that close by, times noticescale / 100. The enemy has to stay in sight that long; a
 * look that loses it starts over. Without one it notices at once, as before. */
#define DOD_GRUNT_NOTICE 1.5f
float DodGrunt_NoticeTime(const DodGruntPool *p, int i, float dist);

/* MOHAA "accuracy" (0..100, retail soldiers mostly 20..100): a factor on the hit chance, 1 at 50 or when unset */
float DodGrunt_AccuracyScale(const DodGruntPool *p, int i);

/* Grenades. A fighting soldier with grenades left now and then throws one at a target DOD_GRUNT_GRENADE_MIN..MAX
 * away instead of firing, at most once every DOD_GRUNT_GRENADE_GAP seconds. MOHAA's German soldiers carry grenades
 * and its American friendlies rarely throw, so the default is 2 for the Axis and 0 for the Allies; "ammo_grenade N"
 * sets it, and a turret crew never throws. */
#define DOD_GRUNT_GRENADE_MIN 300.0f
#define DOD_GRUNT_GRENADE_MAX 1000.0f
#define DOD_GRUNT_GRENADE_GAP 8.0f
#define DOD_GRUNT_GRENADE_CHANCE 0.15f	/* a shot's chance of being a throw instead */
#define DOD_GRUNT_GRENADE_FLEE 280.0f	/* a soldier this near a live grenade runs from it */
int DodGrunt_GrenadesLeft(const DodGruntPool *p, int i);
/* 1 when grunt i throws now rather than fires (and then counts the grenade spent) */
int DodGrunt_TakeGrenadeThrow(DodGruntPool *p, int i, float dist, float now, float roll);
/* The launch velocity that lands a throw from `from` on `to` under gravity (units/s^2), flight time growing with
   range (0.8 .. 1.6 s). */
void DodGrunt_ThrowVelocity(const float from[3], const float to[3], float gravity, float out[3]);
/* Where a soldier at (x, y) runs from a grenade at (gx, gy): `dist` units straight away (any way if on top of it). */
void DodGrunt_FleeSpot(float x, float y, float gx, float gy, float dist, float out[2]);

/* Bytes one grunt costs in the pool (arrays only; the prop's edict is on top). */
int DodGrunt_RowBytes(void);

/* How many grunts to run: the request, never above the pool, never above the edicts that are free minus the reserve. */
int Dod_GruntTargetCount(int requested, int edicts_free);

void DodGrunt_Init(DodGruntPool *p, unsigned seed);
/* Random float in [0, 1). A small xorshift: grunts must not share the engine's RANDOM_* state in host tests. */
float DodGrunt_Rand(DodGruntPool *p);

/* Put grunt i into the world alive at a spawn point. rush: 1 runs forward, 0 wanders. */
void DodGrunt_Spawn(DodGruntPool *p, int i, int team, float x, float y, float z, float yaw, float now, int rush);

/* The look scheduler: fills out[] with up to budget grunt slots whose look is due, starting at the cursor. Returns the
 * count. Looks that were due but over the budget are counted in stats.deferred. Dead and free slots never look. */
int DodGrunt_DueLooks(DodGruntPool *p, float now, int budget, int *out);

/* A look's result. visible: a player of the other side is in plain sight at (tx, ty) at distance dist. Sets the
 * state: shoot inside the firing range, otherwise advance (rush) or keep wandering. */
void DodGrunt_Looked(DodGruntPool *p, int i, float now, int visible, int target, float tx, float ty, float dist, int rush);

/* Per-frame update of one live grunt: moves it along its heading or toward the target's last seen place, advances the
 * walk cycle, turns the body. No traces. Wanderers pick a new heading when their timer runs out. */
void DodGrunt_Move(DodGruntPool *p, int i, float now, float dt);

/* Collision check result for the next DOD_GRUNT_MOVE_CHECK seconds of travel. clear: nothing in the way. When blocked
 * the grunt stops and turns away (by a random 60 to 180 degrees) and the check repeats at the next due time. */
void DodGrunt_MoveChecked(DodGruntPool *p, int i, int clear);
int DodGrunt_CheckDue(DodGruntPool *p, int i, float now);
/* The ground distance the next check should probe along the heading. */
float DodGrunt_ProbeDistance(const DodGruntPool *p, int i);

/* Shooting. A grunt fires when it stands in SHOOT, has a target and its cooldown is up. Returns 1 and re-arms the
 * cooldown (1.0 to 2.0 s, shorter with skill 0..3) when a shot is due now. */
int DodGrunt_ShotDue(DodGruntPool *p, int i, float now, int skill);
/* Chance that a shot lands, 0..1: high up close, thin at range, better with skill 0..3. */
float DodGrunt_HitChance(float dist, int skill);
/* One shot's outcome from a random draw in [0, 1). */
int DodGrunt_ShotHits(float dist, int skill, float roll);

/* Damage taken. Returns 1 when this killed it. Dead grunts lie there DOD_GRUNT_RESPAWN seconds. */
int DodGrunt_Hurt(DodGruntPool *p, int i, int damage, float now);
int DodGrunt_RespawnDue(const DodGruntPool *p, int i, float now);

/* ---- script control (MOHAA actors) ---- */
/* A free slot for a script actor, searched from the top so the dod_grunts count (which fills from slot 0) rarely meets
 * it. -1 when the pool is full. */
int DodGrunt_FreeScriptSlot(const DodGruntPool *p);
/* Put a script-owned grunt in the world. It holds still, AI on, until told otherwise. */
void DodGrunt_SpawnScripted(DodGruntPool *p, int i, int team, float x, float y, float z, float yaw, float now);
/* ai_on / ai_off. Switching off drops the target and any firing; the grunt holds or finishes its move order. */
void DodGrunt_SetAI(DodGruntPool *p, int i, int on);
/* attackplayer: AI on, and run at what it sees instead of holding. */
void DodGrunt_SetAttack(DodGruntPool *p, int i, int on);
/* MOHAA actor settings: value is a distance in GoldSrc units (degrees for FOV); LEASH and TETHER also take the
 * leash centre (x, y). LEASH centres on the actor's spot now when x and y are both 0; a negative LEASH value keeps
 * the radius and only re-centres it there (MOHAA resetleash). */
enum { DOD_GRUNT_SIGHT_RANGE = 0, DOD_GRUNT_HEARING, DOD_GRUNT_FOV, DOD_GRUNT_LEASH, DOD_GRUNT_TETHER,
	DOD_GRUNT_MINDIST, DOD_GRUNT_MAXDIST, DOD_GRUNT_SHARE_RANGE,
	DOD_GRUNT_TURNSPEED,	/* degrees a second */
	DOD_GRUNT_NOTICESCALE	/* MOHAA noticescale (100 retail's default; 0 notices at once) */
};
void DodGrunt_SetParam(DodGruntPool *p, int i, int param, float value, float x, float y);
/* the sight range, hearing range and cosine of the half field of view this grunt looks with */
float DodGrunt_SightRange(const DodGruntPool *p, int i);
float DodGrunt_HearingRange(const DodGruntPool *p, int i);
float DodGrunt_FovCos(const DodGruntPool *p, int i);
/* Alerting each other (retail MOHAA: an actor shares its enemy with allies inside its enemysharerange, and gunfire
 * turns heads). Both only touch soldiers that are free to react: alive, AI on, no enemy now or in memory, and not on a
 * script's walk (a patrol walk counts as free and ends).
 *
 * DodGrunt_ShareEnemy: grunt i has just seen an enemy. Allies of its side within its share range (enemysharerange,
 * default DOD_GRUNT_SHARE; "enemysharerange 0" shares with no one) learn where the enemy is: they remember the spot as if
 * they had seen it (so a mission soldier goes for cover toward it and an attacker runs at it), turn to it and look at
 * once. Fills out[] with up to max of them and returns the count.
 *
 * DodGrunt_HearShot: a shot was fired at (x, y) by someone of shooter_team (0: no side). Soldiers of the other sides
 * within earshot (DOD_GRUNT_GUNFIRE, or their hearing if further) turn toward it and look at once; nothing is
 * remembered, so they fight only if the look then finds the shooter. Fills out[] and returns the count. */
#define DOD_GRUNT_SHARE 600.0f		/* GoldSrc units, about 780 MOHAA units */
#define DOD_GRUNT_GUNFIRE 1200.0f	/* a shot is heard this far */
float DodGrunt_ShareRange(const DodGruntPool *p, int i);
int DodGrunt_ShareEnemy(DodGruntPool *p, int i, float now, int *out, int max);
int DodGrunt_HearShot(DodGruntPool *p, int shooter_team, float x, float y, float now, int *out, int max);
/* The curious state (retail MOHAA's actors sit in it between idle and attack): a mission soldier that hears a shot
 * and whose look then finds no one goes to see. It turns to the noise at once (DodGrunt_HearShot), waits
 * DOD_GRUNT_CURIOUS_WAIT seconds, walks toward the spot until it is DOD_GRUNT_CURIOUS_NEAR away (or for at most
 * DOD_GRUNT_CURIOUS_WALK seconds, and never past its leash), then stands looking left and right of it for
 * DOD_GRUNT_CURIOUS_LOOK seconds and holds there. Seeing an enemy, being told of one, a script order or ai_off ends it.
 * The noise spot is kept in target_x/target_y, which only count as an enemy's place while target_seen is fresh.
 * Only soldiers a script owns go (co-op grunts and turret crews just turn), and only when the noise is further than
 * DOD_GRUNT_CURIOUS_NEAR. The timings are the port's choice; retail's own were not measured. */
enum { DOD_GRUNT_CURIOUS_NONE = 0, DOD_GRUNT_CURIOUS_WAITING, DOD_GRUNT_CURIOUS_WALKING, DOD_GRUNT_CURIOUS_LOOKING };
#define DOD_GRUNT_CURIOUS_NEWS 0x80	/* set with WALKING when the walk starts; DodGrunt_TakeCuriousWalk clears it */
#define DOD_GRUNT_CURIOUS_WAIT 1.0f
#define DOD_GRUNT_CURIOUS_WALK 8.0f
#define DOD_GRUNT_CURIOUS_LOOK 4.0f
#define DOD_GRUNT_CURIOUS_NEAR 250.0f
/* the curious phase of grunt i (DOD_GRUNT_CURIOUS_*) */
int DodGrunt_Curious(const DodGruntPool *p, int i);
/* 1 once when grunt i sets off to look into a noise (the host logs it) */
int DodGrunt_TakeCuriousWalk(DodGruntPool *p, int i);
/* walkto / runto: head for (x, y) ignoring what it sees; on arrival it holds and order_done is set. */
void DodGrunt_OrderMove(DodGruntPool *p, int i, float x, float y, int run);
/* Drop a move order without the done event; the grunt holds where it is. */
void DodGrunt_OrderStop(DodGruntPool *p, int i);
/* turnto / lookat: face (tx, ty). A holding grunt turns there; one with a move order keeps walking. */
void DodGrunt_Face(DodGruntPool *p, int i, float tx, float ty);
/* 1 once after a move order arrived (the host turns it into the script's "movedone"). */
int DodGrunt_TakeOrderDone(DodGruntPool *p, int i);

/* MOHAA turret gunner (an actor whose map target is a turretweapon, or type_attack "turret" beside one): it stays
 * at the gun, carries the MG42, and watches an arc of arc_half degrees each side of the gun's yaw. heading keeps
 * the gun's yaw, so the arc does not turn with the body. */
#define DOD_GRUNT_TURRET_ARC 60.0f	/* degrees each side when the turret sets none */
#define DOD_GRUNT_TURRET_LEASH 24.0f
void DodGrunt_ManTurret(DodGruntPool *p, int i, float gun_yaw, float arc_half, int mg_weapon);
/* The yaw a grunt's field of view is centred on: the gun's for a turret gunner, else the body's. */
float DodGrunt_LookYaw(const DodGruntPool *p, int i);

/* Facing: the yaw a grunt should look toward a point from its place. */
float DodGrunt_YawTo(float x, float y, float tx, float ty);

#ifdef __cplusplus
}
#endif

#endif
