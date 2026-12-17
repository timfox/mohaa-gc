#include "dod_grunts.h"
#include "dod_weapons.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void test_count(void)
{
	assert(Dod_GruntTargetCount(0, 400) == 0);
	assert(Dod_GruntTargetCount(10, 400) == 10);
	assert(Dod_GruntTargetCount(500, 400) == DOD_GRUNT_MAX);
	/* the edict reserve: with 40 free and 24 held back only 16 fit */
	assert(Dod_GruntTargetCount(30, 40) == 16);
	assert(Dod_GruntTargetCount(30, 10) == 0);
	assert(Dod_GruntTargetCount(-3, 400) == 0);
}

static void test_row_is_small(void)
{
	/* the whole point: a row is tens of bytes, not a client slot */
	assert(DodGrunt_RowBytes() < 116);	/* 114 with the curious state */
	assert(sizeof(DodGruntPool) < 6500);
}

static void test_look_budget_and_stagger(void)
{
	DodGruntPool p;
	int out[DOD_GRUNT_SENSE_BUDGET], i, n, total = 0, seen[DOD_GRUNT_MAX];
	float now = 0.0f;
	DodGrunt_Init(&p, 7);
	for (i = 0; i < 32; i++)
		DodGrunt_Spawn(&p, i, DOD_TEAM_AXIS, (float)i * 10.0f, 0, 0, 0, 0.0f, 1);
	memset(seen, 0, sizeof(seen));
	/* run 2 seconds at 60 FPS: no frame exceeds the budget, every grunt looks, and looks are not bunched */
	for (int f = 0; f < 120; f++, now += 1.0f / 60.0f) {
		n = DodGrunt_DueLooks(&p, now, DOD_GRUNT_SENSE_BUDGET, out);
		assert(n <= DOD_GRUNT_SENSE_BUDGET);
		for (i = 0; i < n; i++) {
			seen[out[i]]++;
			DodGrunt_Looked(&p, out[i], now, 0, 0, 0, 0, 0, 1);
		}
		total += n;
	}
	for (i = 0; i < 32; i++)
		assert(seen[i] >= 4);	/* about 3 per second */
	assert(total >= 32 * 4 && total <= 32 * 9);
	assert(p.stats.looks == (unsigned)total);
}

static void test_dead_never_look(void)
{
	DodGruntPool p;
	int out[4];
	DodGrunt_Init(&p, 3);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_ALLIES, 0, 0, 0, 0, 0.0f, 0);
	assert(DodGrunt_Hurt(&p, 0, 1000, 1.0f) == 1);
	assert(DodGrunt_DueLooks(&p, 5.0f, 4, out) == 0);
	assert(!DodGrunt_RespawnDue(&p, 0, 5.0f));
	assert(DodGrunt_RespawnDue(&p, 0, 1.0f + DOD_GRUNT_RESPAWN));
	assert(DodGrunt_Hurt(&p, 0, 5, 5.0f) == 0);	/* the dead take no more */
}

static void test_states(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 11);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f, 0);
	assert(p.state[0] == DOD_GRUNT_WANDER);
	DodGrunt_Looked(&p, 0, 1.0f, 1, 1, 400, 0, 400, 0);
	assert(p.state[0] == DOD_GRUNT_SHOOT && p.target[0] == 1);
	DodGrunt_Looked(&p, 0, 1.4f, 1, 1, 2000, 0, 2000, 1);
	assert(p.state[0] == DOD_GRUNT_ADVANCE);
	DodGrunt_Looked(&p, 0, 1.8f, 0, 0, 0, 0, 0, 0);
	assert(p.state[0] == DOD_GRUNT_ADVANCE || p.state[0] == DOD_GRUNT_WANDER);
	assert(p.target[0] == 0);
}

static void test_rusher_runs_to_target_and_stops_close(void)
{
	DodGruntPool p;
	float now = 0.0f;
	DodGrunt_Init(&p, 5);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 90.0f, 0.0f, 1);
	DodGrunt_Looked(&p, 0, 0.0f, 1, 1, 1000.0f, 0.0f, 1000.0f, 1);
	for (int f = 0; f < 600; f++, now += 1.0f / 60.0f) {
		DodGrunt_Looked(&p, 0, now, 1, 1, 1000.0f, 0.0f, fabsf(1000.0f - p.x[0]), 1);
		DodGrunt_Move(&p, 0, now, 1.0f / 60.0f);
	}
	/* it ran at the target along +x and stopped about DOD_GRUNT_CLOSE short of it */
	assert(p.x[0] > 1000.0f - DOD_GRUNT_CLOSE * 3.0f - 1.0f);
	assert(p.x[0] < 1000.0f - DOD_GRUNT_CLOSE + DOD_GRUNT_RUN / 60.0f + 1.0f);
	assert(fabsf(p.y[0]) < 1.0f);
}

static void test_rusher_without_target_runs_its_heading(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 5);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0.0f, 0.0f, 1);
	for (int f = 0; f < 60; f++)
		DodGrunt_Move(&p, 0, 0.0f, 1.0f / 60.0f);
	assert(fabsf(p.x[0] - DOD_GRUNT_RUN) < 2.0f);
}

static void test_blocked_stops_and_turns(void)
{
	DodGruntPool p;
	float h;
	DodGrunt_Init(&p, 9);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0.0f, 0.0f, 0);
	h = p.heading[0];
	DodGrunt_MoveChecked(&p, 0, 0);
	assert(p.blocked[0] == 1);
	assert(fabsf(p.heading[0] - h) >= 59.0f);
	{
		float x = p.x[0];
		DodGrunt_Move(&p, 0, 0.0f, 0.1f);
		assert(p.x[0] == x);	/* held still until the next check clears it */
	}
	DodGrunt_MoveChecked(&p, 0, 1);
	assert(p.blocked[0] == 0);
}

static void test_move_check_stagger(void)
{
	DodGruntPool p;
	int checks = 0;
	float now = 0.0f;
	DodGrunt_Init(&p, 2);
	for (int i = 0; i < 32; i++)
		DodGrunt_Spawn(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f, 1);
	for (int f = 0; f < 60; f++, now += 1.0f / 60.0f)
		for (int i = 0; i < 32; i++)
			checks += DodGrunt_CheckDue(&p, i, now);
	/* about 6.7 a second each: a few hundred hull traces a second for 32 grunts, 5 or so per frame */
	assert(checks >= 32 * 6 && checks <= 32 * 8);
}

static void test_shooting(void)
{
	DodGruntPool p;
	int shots = 0;
	float now = 0.0f;
	DodGrunt_Init(&p, 4);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f, 0);
	assert(!DodGrunt_ShotDue(&p, 0, 10.0f, 1));	/* not shooting */
	DodGrunt_Looked(&p, 0, 0.0f, 1, 1, 300, 0, 300, 0);
	for (int f = 0; f < 600; f++, now += 1.0f / 60.0f)
		shots += DodGrunt_ShotDue(&p, 0, now, 0);
	assert(shots >= 4 && shots <= 11);	/* one every 1 to 2 s over 10 s */
	assert(DodGrunt_HitChance(100, 0) > DodGrunt_HitChance(1500, 0));
	assert(DodGrunt_HitChance(500, 3) > DodGrunt_HitChance(500, 0));
	assert(DodGrunt_HitChance(100000, 0) >= 0.05f && DodGrunt_HitChance(0, 3) <= 0.95f);
	assert(DodGrunt_ShotHits(100, 0, 0.1f) && !DodGrunt_ShotHits(1700, 0, 0.5f));
}

static void test_rand_range(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 1);
	for (int i = 0; i < 10000; i++) {
		float r = DodGrunt_Rand(&p);
		assert(r >= 0.0f && r < 1.0f);
	}
}

static void test_script_actor(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 3);
	const int i = DodGrunt_FreeScriptSlot(&p);
	assert(i == DOD_GRUNT_MAX - 1);
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f);
	assert(p.state[i] == DOD_GRUNT_HOLD && p.script[i] == (DOD_GRUNT_SCRIPTED | DOD_GRUNT_HEED_DISGUISE));
	assert(DodGrunt_FreeScriptSlot(&p) == DOD_GRUNT_MAX - 2);
	/* holding: a far enemy turns it but does not make it wander; a close one makes it shoot */
	DodGrunt_Looked(&p, i, 0.1f, 1, 2, 0, 1000, 1000, 0);
	assert(p.state[i] == DOD_GRUNT_HOLD && fabsf(p.heading[i] - 90.0f) < 0.01f);
	DodGrunt_Looked(&p, i, 0.2f, 1, 2, 100, 0, 100, 0);
	assert(p.state[i] == DOD_GRUNT_SHOOT);
	DodGrunt_Looked(&p, i, 0.3f, 0, 0, 0, 0, 0, 1);
	assert(p.state[i] == DOD_GRUNT_HOLD);	/* the cvar's rush does not apply to script actors */
	/* ai off: blind and still */
	DodGrunt_SetAI(&p, i, 0);
	DodGrunt_Looked(&p, i, 0.4f, 1, 2, 100, 0, 100, 0);
	assert(p.state[i] == DOD_GRUNT_HOLD && p.target[i] == 0);
	assert(!DodGrunt_ShotDue(&p, i, 10.0f, 1));
	float x0 = p.x[i];
	DodGrunt_Move(&p, i, 1.0f, 0.1f);
	assert(p.x[i] == x0);
	/* runto: arrives, holds, reports once */
	DodGrunt_OrderMove(&p, i, 400, 0, 1);
	float now = 1.0f;
	int f;
	for (f = 0; f < 200 && !p.order_done[i]; f++, now += 0.05f) {
		DodGrunt_Looked(&p, i, now, 1, 2, 100, 0, 100, 0);	/* an order wins over what it sees */
		assert(p.state[i] == DOD_GRUNT_ADVANCE);
		DodGrunt_Move(&p, i, now, 0.05f);
	}
	assert(f < 60);			/* 400 units at 190 u/s: a bit over 2 s */
	assert(fabsf(p.x[i] - 400.0f) <= DOD_GRUNT_ARRIVE + 0.01f);
	assert(p.state[i] == DOD_GRUNT_HOLD);
	assert(DodGrunt_TakeOrderDone(&p, i) == 1 && DodGrunt_TakeOrderDone(&p, i) == 0);
	/* a walk the world blocks gives up after DOD_GRUNT_ORDER_STALL s and arrives at its point */
	DodGrunt_OrderMove(&p, i, p.x[i] + 300.0f, p.y[i], 0);
	{
		const float goal = p.order_x[i];
		for (f = 0; f < 200 && !p.order_done[i]; f++, now += 0.05f) {
			p.blocked[i] = 1;	/* every collision check stops it */
			DodGrunt_Move(&p, i, now, 0.05f);
		}
		assert(p.order_done[i] && f >= 75 && f <= 85);	/* about 4 s */
		assert(p.x[i] == goal && p.state[i] == DOD_GRUNT_HOLD);
		p.blocked[i] = 0;
		assert(DodGrunt_TakeOrderDone(&p, i) == 1);
	}
	/* turnto */
	DodGrunt_Face(&p, i, p.x[i], p.y[i] - 100.0f);
	for (f = 0; f < 20; f++)
		DodGrunt_Move(&p, i, now, 0.05f);
	assert(fabsf(p.yaw[i] + 90.0f) < 0.5f);
	/* attackplayer: AI back on, runs at a far enemy */
	DodGrunt_SetAttack(&p, i, 1);
	DodGrunt_Looked(&p, i, now, 1, 2, p.x[i] + 1500.0f, p.y[i], 1500, 0);
	assert(p.state[i] == DOD_GRUNT_ADVANCE);
	/* a dead script actor never comes back */
	assert(DodGrunt_Hurt(&p, i, 1000, now));
	assert(!DodGrunt_RespawnDue(&p, i, now + 1000.0f));
	/* an ordinary grunt still does */
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f, 0);
	assert(p.script[0] == 0);
	assert(DodGrunt_Hurt(&p, 0, 1000, 0.0f) && DodGrunt_RespawnDue(&p, 0, DOD_GRUNT_RESPAWN));
}

/* MOHAA actor settings: a leashed actor chasing its enemy stops at the leash edge, maxdist stops it at range,
   mindist makes it back off, and sight/hearing/fov change what it notices */
static void test_actor_settings(void)
{
	DodGruntPool p;
	int i = 0, f;
	float now = 0.0f;
	DodGrunt_Init(&p, 9);
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, 0);
	DodGrunt_SetAttack(&p, i, 1);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_LEASH, 200, 0, 0);
	assert(p.leash_r[i] == 200 && p.leash_x[i] == 0 && p.leash_y[i] == 0);
	for (f = 0; f < 200; f++, now += 0.05f) {
		DodGrunt_Looked(&p, i, now, 1, 2, 2000, 0, 2000 - p.x[i], 0);
		DodGrunt_Move(&p, i, now, 0.05f);
	}
	assert(p.x[i] <= 200.0f && p.x[i] > 150.0f);	/* ran out to the leash, no further */
	/* maxdist: closes to 600 and holds */
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, now);
	DodGrunt_SetAttack(&p, i, 1);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_MAXDIST, 600, 0, 0);
	for (f = 0; f < 300; f++, now += 0.05f) {
		DodGrunt_Looked(&p, i, now, 1, 2, 1500, 0, 1500 - p.x[i], 0);
		DodGrunt_Move(&p, i, now, 0.05f);
	}
	assert(p.x[i] > 850.0f && p.x[i] < 950.0f);
	/* mindist: backs away from an enemy that is too near */
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, now);
	DodGrunt_SetAttack(&p, i, 1);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_MINDIST, 300, 0, 0);
	p.state[i] = DOD_GRUNT_ADVANCE;
	p.target_x[i] = 100; p.target_y[i] = 0; p.target_seen[i] = now;
	for (f = 0; f < 10; f++, now += 0.05f)
		DodGrunt_Move(&p, i, now, 0.05f);
	assert(p.x[i] < -10.0f);
	/* perception settings */
	DodGrunt_SetParam(&p, i, DOD_GRUNT_SIGHT_RANGE, 900, 0, 0);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_HEARING, 0, 0, 0);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_FOV, 90, 0, 0);
	assert(DodGrunt_SightRange(&p, i) == 900.0f && DodGrunt_HearingRange(&p, i) == 300.0f);
	assert(fabsf(DodGrunt_FovCos(&p, i) - 0.7071f) < 0.01f);
	/* a patrol walk (soft order) ends when an enemy comes into sight; a script order does not */
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, now);
	DodGrunt_OrderMove(&p, i, 500, 0, 0);
	p.script[i] |= DOD_GRUNT_SOFT_ORDER;
	DodGrunt_Looked(&p, i, now, 1, 2, 400, 0, 400, 0);
	assert(p.order[i] == DOD_GRUNT_ORDER_NONE && p.target[i] == 2);
	DodGrunt_OrderMove(&p, i, 500, 0, 0);
	DodGrunt_Looked(&p, i, now, 1, 2, 400, 0, 400, 0);
	assert(p.order[i] != DOD_GRUNT_ORDER_NONE && p.target[i] == 0);
	/* a fresh spawn forgets them */
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 0, 0, 0, 0, now);
	assert(DodGrunt_SightRange(&p, i) == DOD_GRUNT_SIGHT && !p.leash_r[i] && !p.maxdist[i]);
}

/* A turret gunner: stays at the gun, keeps the gun's heading as its arc centre, fires anything it sees in bursts. */
static void test_turret_gunner(void)
{
	DodGruntPool p;
	const int i = 3;
	const float now = 10.0f;
	DodGrunt_Init(&p, 7);
	p.cap = 8;
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 100, 100, 0, 0, now);
	DodGrunt_ManTurret(&p, i, 270.0f, 0.0f, DOD_WEAPON_MG42);
	assert(p.script[i] & DOD_GRUNT_TURRET);
	assert(p.gun[i] == DOD_WEAPON_MG42 + 1);
	assert(p.leash_r[i] == (short)DOD_GRUNT_TURRET_LEASH && p.leash_x[i] == 100 && p.leash_y[i] == 100);
	assert(fabsf(DodGrunt_FovCos(&p, i) - cosf(DOD_GRUNT_TURRET_ARC * 0.017453293f)) < 0.01f);
	assert(DodGrunt_LookYaw(&p, i) == 270.0f);
	/* far beyond rifle range: the MG still fires, and the arc does not swing toward the target */
	DodGrunt_Looked(&p, i, now, 1, 2, 100, -1500, 1600, 0);
	assert(p.state[i] == DOD_GRUNT_SHOOT && p.target[i] == 2);
	assert(DodGrunt_LookYaw(&p, i) == 270.0f);
	/* a blocked check never turns its arc */
	DodGrunt_MoveChecked(&p, i, 0);
	assert(DodGrunt_LookYaw(&p, i) == 270.0f);
	/* bursts: well under a second between shots */
	p.next_fire[i] = 0.0f;
	assert(DodGrunt_ShotDue(&p, i, now, 1));
	assert(p.next_fire[i] - now < 0.5f);
	/* out of sight: it holds the gun */
	DodGrunt_Looked(&p, i, now + 1.0f, 0, 0, 0, 0, 0, 0);
	assert(p.state[i] == DOD_GRUNT_HOLD);
}

/* MOHAA resetleash: a negative LEASH keeps the radius and centres it where the actor stands */
static void test_reset_leash(void)
{
	DodGruntPool p;
	const int i = 2;
	DodGrunt_Init(&p, 3);
	p.cap = 4;
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 10, 20, 0, 0, 1.0f);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_LEASH, 300, 0, 0);
	p.x[i] = 500; p.y[i] = 600;
	DodGrunt_SetParam(&p, i, DOD_GRUNT_LEASH, -1, 0, 0);
	assert(p.leash_r[i] == 300 && p.leash_x[i] == 500 && p.leash_y[i] == 600);
	DodGrunt_SpawnScripted(&p, i, DOD_TEAM_AXIS, 10, 20, 0, 0, 1.0f);
	DodGrunt_SetParam(&p, i, DOD_GRUNT_LEASH, -1, 0, 0);
	assert(p.leash_r[i] == 256 && p.leash_x[i] == 10);
}

/* MOHAA accuracy scales the hit chance: unset 1, 50 is 1, 100 doubles, 0 floors at 0.2 */
static void test_accuracy_scale(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 5);
	p.cap = 2;
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 0, 0, 0, 1.0f);
	assert(DodGrunt_AccuracyScale(&p, 1) == 1.0f);
	p.accuracy[1] = 51;
	assert(fabsf(DodGrunt_AccuracyScale(&p, 1) - 1.0f) < 0.001f);
	p.accuracy[1] = 101;
	assert(fabsf(DodGrunt_AccuracyScale(&p, 1) - 2.0f) < 0.001f);
	p.accuracy[1] = 1;
	assert(fabsf(DodGrunt_AccuracyScale(&p, 1) - 0.2f) < 0.001f);
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 0, 0, 0, 1.0f);
	assert(p.accuracy[1] == 0);
}

/* grenades: Axis carry 2 by default, Allies none, ammo_grenade overrides, a turret crew never throws; a throw needs
   range, the gap and the roll; the lob lands on its mark; flee runs straight away */
static void test_grenades(void)
{
	DodGruntPool p;
	float from[3] = {0, 0, 0}, to[3] = {600, 0, 0}, v[3], out[2];
	float t;
	DodGrunt_Init(&p, 7);
	DodGrunt_Spawn(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 0, 0.0f, 0);
	DodGrunt_Spawn(&p, 1, DOD_TEAM_ALLIES, 0, 0, 0, 0, 0.0f, 0);
	assert(DodGrunt_GrenadesLeft(&p, 0) == 2);
	assert(DodGrunt_GrenadesLeft(&p, 1) == 0);
	assert(!DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 1.0f, 0.0f));	/* too soon after spawning */
	assert(!DodGrunt_TakeGrenadeThrow(&p, 0, 100.0f, 10.0f, 0.0f));	/* too close */
	assert(!DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 10.0f, 0.9f));	/* the roll said shoot */
	assert(DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 10.0f, 0.0f));
	assert(DodGrunt_GrenadesLeft(&p, 0) == 1);
	assert(!DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 12.0f, 0.0f));	/* the gap */
	assert(DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 20.0f, 0.0f));
	assert(DodGrunt_GrenadesLeft(&p, 0) == 0);
	assert(!DodGrunt_TakeGrenadeThrow(&p, 0, 500.0f, 40.0f, 0.0f));	/* none left */
	p.grenades[1] = 4 + 1;	/* ammo_grenade 4 */
	assert(DodGrunt_GrenadesLeft(&p, 1) == 4);
	p.script[1] |= DOD_GRUNT_TURRET;
	assert(DodGrunt_GrenadesLeft(&p, 1) == 0);
	DodGrunt_ThrowVelocity(from, to, 800.0f, v);
	t = 1.0f;	/* 600 units: one second */
	assert(fabsf(v[0] - 600.0f) < 0.01f && fabsf(v[2] - 400.0f) < 0.01f);
	assert(fabsf(v[0] * t - 600.0f) < 0.01f && fabsf(v[2] * t - 0.5f * 800.0f * t * t) < 0.01f);	/* lands at z 0 */
	DodGrunt_FleeSpot(100, 0, 0, 0, 360, out);
	assert(fabsf(out[0] - 460.0f) < 0.01f && fabsf(out[1]) < 0.01f);
}

/* enemysharerange: a soldier's first sight tells allies in range (not the far one, not the other side, not one with
   AI off or on a script walk); a patrol walk ends; "enemysharerange 0" shares with no one; gunfire turns the other
   side's soldiers in earshot toward the shot */
static void test_share_and_hear(void)
{
	DodGruntPool p;
	int out[8], n, k;
	memset(&p, 0, sizeof(p));
	DodGrunt_Init(&p, 11);
	for (k = 0; k < 6; k++)
		DodGrunt_SpawnScripted(&p, k, DOD_TEAM_AXIS, (float)(k * 200), 0, 0, 90.0f, 0.0f);
	DodGrunt_SpawnScripted(&p, 6, DOD_TEAM_ALLIES, 100, 0, 0, 90.0f, 0.0f);
	p.script[2] |= DOD_GRUNT_AI_OFF;			/* 400 away, in a cutscene */
	DodGrunt_OrderMove(&p, 3, 600, 500, 0);		/* 600 away, on a script walk */
	DodGrunt_OrderMove(&p, 1, 200, 500, 0);		/* 200 away, on a patrol walk */
	p.script[1] |= DOD_GRUNT_SOFT_ORDER;
	/* 5 is 1000 away: out of the default range */
	assert(DodGrunt_ShareRange(&p, 0) == DOD_GRUNT_SHARE);
	assert(DodGrunt_ShareEnemy(&p, 0, 5.0f, out, 8) == 0);	/* no enemy yet */
	DodGrunt_Looked(&p, 0, 5.0f, 1, 1, -500, 300, 600, 0);
	assert(p.target[0] == 1);
	n = DodGrunt_ShareEnemy(&p, 0, 5.0f, out, 8);
	assert(n == 1 && out[0] == 1);
	assert(p.order[1] == DOD_GRUNT_ORDER_NONE && !(p.script[1] & DOD_GRUNT_SOFT_ORDER));
	assert(p.target_x[1] == -500 && p.target_y[1] == 300 && p.target_seen[1] == 5.0f && p.next_look[1] == 5.0f);
	assert(p.state[1] == DOD_GRUNT_HOLD);
	assert(fabsf(p.heading[1] - DodGrunt_YawTo(200, 0, -500, 300)) < 0.01f);
	assert(p.target_seen[2] < 0 && p.target_seen[3] < 0 && p.target_seen[5] < 0 && p.target_seen[6] < 0);
	assert(p.order[3] == DOD_GRUNT_ORDER_WALK);
	/* told once: a second share finds nobody new */
	assert(DodGrunt_ShareEnemy(&p, 0, 5.5f, out, 8) == 0);
	/* a wider range reaches 5; an attacker runs at the spot */
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_SHARE_RANGE, 1100.0f, 0, 0);
	DodGrunt_SetAttack(&p, 5, 1);
	n = DodGrunt_ShareEnemy(&p, 0, 6.0f, out, 8);
	assert(n == 2 && out[0] == 4 && out[1] == 5 && p.state[5] == DOD_GRUNT_ADVANCE);
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_SHARE_RANGE, 0.0f, 0, 0);
	assert(DodGrunt_ShareRange(&p, 0) == 0.0f);
	assert(DodGrunt_ShareEnemy(&p, 0, 20.0f, out, 8) == 0);
	assert(p.stats.shared == 3);

	/* gunfire, once the shared news has faded: the Allied shot at (900, -400) turns the free Germans in earshot, not
	   their own side, a cutscene actor, one still fighting (0), one on a script walk (3), or one far off (7) */
	DodGrunt_SpawnScripted(&p, 7, DOD_TEAM_AXIS, 5000, 0, 0, 0, 0.0f);
	assert(DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 900, -400, 7.0f, out, 8) == 0);	/* 1, 4, 5 still remember */
	n = DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 900, -400, 20.0f, out, 8);
	assert(n == 3 && out[0] == 1 && out[1] == 4 && out[2] == 5);
	assert(fabsf(p.heading[4] - DodGrunt_YawTo(800, 0, 900, -400)) < 0.01f);
	assert(p.next_look[4] <= 20.1f && p.target_seen[4] < 20.0f - DOD_GRUNT_MEMORY);	/* turned, nothing remembered */
	assert(p.order[3] == DOD_GRUNT_ORDER_WALK);
	/* no side (0): everyone free in earshot hears it, the Allied soldier too */
	n = DodGrunt_HearShot(&p, 0, 100, 0, 20.0f, out, 8);
	assert(n == 4 && out[0] == 1 && out[1] == 4 && out[2] == 5 && out[3] == 6);
	assert(p.stats.heard == 7);
}

/* MOHAA immune / removeimmune: kinds add up and come off one by one; a respawn clears them */
static void test_immune(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 3);
	p.cap = 2;
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_ALLIES, 0, 0, 0, 0, 1.0f);
	assert(!DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_BULLET));
	DodGrunt_SetImmune(&p, 1, DOD_GRUNT_IMMUNE_BULLET | DOD_GRUNT_IMMUNE_EXPLOSION, 1);
	assert(DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_BULLET));
	assert(DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_EXPLOSION | DOD_GRUNT_IMMUNE_FIRE));
	assert(!DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_FIRE));
	DodGrunt_SetImmune(&p, 1, DOD_GRUNT_IMMUNE_BULLET, 0);
	assert(!DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_BULLET) && DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_EXPLOSION));
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_ALLIES, 0, 0, 0, 0, 1.0f);
	assert(!DodGrunt_Immune(&p, 1, DOD_GRUNT_IMMUNE_EXPLOSION));
}

/* MOHAA turnspeed: 90 degrees a second takes a second to turn 90; unset turns at 360 */
static void test_turnspeed(void)
{
	DodGruntPool p;
	float now = 1.0f;
	int k;
	DodGrunt_Init(&p, 3);
	p.cap = 2;
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 0, 0, 0, now);
	assert(DodGrunt_TurnSpeed(&p, 1) == DOD_GRUNT_TURN);
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_TURNSPEED, 90, 0, 0);
	assert(DodGrunt_TurnSpeed(&p, 1) == 88.0f);	/* 4-degree steps */
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_TURNSPEED, 92, 0, 0);
	assert(DodGrunt_TurnSpeed(&p, 1) == 92.0f);
	DodGrunt_Face(&p, 1, 0, 100);	/* 90 degrees to its left */
	for (k = 0; k < 5; k++, now += 0.1f)
		DodGrunt_Move(&p, 1, now, 0.1f);
	assert(fabsf(p.yaw[1] - 46.0f) < 0.5f);	/* half a second at 92: 46 degrees, not there yet */
	for (k = 0; k < 6; k++, now += 0.1f)
		DodGrunt_Move(&p, 1, now, 0.1f);
	assert(fabsf(p.yaw[1] - 90.0f) < 0.01f);
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_TURNSPEED, 2, 0, 0);
	assert(DodGrunt_TurnSpeed(&p, 1) == 4.0f);	/* a set turnspeed under 4 still turns */
}

/* MOHAA noticescale: a scripted soldier with one takes a moment to notice a new enemy, longer far off and with a
   larger scale; losing sight starts over; one it remembers is picked up at once; unset notices at once */
static void test_noticescale(void)
{
	DodGruntPool p;
	DodGrunt_Init(&p, 3);
	p.cap = 2;
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 0, 0, 0, 1.0f);
	assert(DodGrunt_NoticeTime(&p, 1, 1000) == 0.0f);
	DodGrunt_Looked(&p, 1, 2.0f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 3);	/* unset: at once */

	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 0, 0, 0, 1.0f);
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_NOTICESCALE, 100, 0, 0);
	/* the edge of its sight (1800): 1.5 s; half way: 0.75 s; close by: a tenth; noticescale 50 halves it */
	assert(fabsf(DodGrunt_NoticeTime(&p, 1, 1800) - 1.5f) < 0.01f);
	assert(fabsf(DodGrunt_NoticeTime(&p, 1, 900) - 0.75f) < 0.01f);
	assert(fabsf(DodGrunt_NoticeTime(&p, 1, 10) - 0.15f) < 0.01f);
	DodGrunt_Looked(&p, 1, 2.0f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 0 && p.state[1] == DOD_GRUNT_HOLD);	/* seen, not noticed yet */
	assert(fabsf(p.heading[1]) < 0.01f);	/* it turns to look */
	DodGrunt_Looked(&p, 1, 2.4f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 0);
	DodGrunt_Looked(&p, 1, 2.8f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 3);	/* 0.8 s in sight: noticed */
	/* out of sight for longer than it remembers, then back: it has to notice again */
	DodGrunt_Looked(&p, 1, 3.0f, 0, 0, 0, 0, 0, 0);
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 1.0f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 0);
	/* a look that loses it starts the count over */
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 1.4f, 0, 0, 0, 0, 0, 0);
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 1.8f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 0);
	/* lost for a moment while fighting: it still remembers, so it picks the enemy up again at once */
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 2.6f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 3);
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 2.9f, 0, 0, 0, 0, 0, 0);
	DodGrunt_Looked(&p, 1, 3.0f + DOD_GRUNT_MEMORY + 3.2f, 1, 3, 900, 0, 900, 0);
	assert(p.target[1] == 3);
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_NOTICESCALE, 50, 0, 0);
	assert(fabsf(DodGrunt_NoticeTime(&p, 1, 1800) - 0.75f) < 0.01f);
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_NOTICESCALE, 0, 0, 0);
	assert(DodGrunt_NoticeTime(&p, 1, 1800) == 0.0f);	/* 0: at once */
}

/* The curious state: a mission soldier hears a shot it cannot see, waits a moment, walks toward the spot, stops
   DOD_GRUNT_CURIOUS_NEAR short of it, looks about and holds. A sighting, a script order, a leash or a near shot end
   or skip it; co-op grunts and turret crews only turn. */
static void run_frames(DodGruntPool *p, int i, float *now, float secs)
{
	int k, n = (int)(secs / 0.05f + 0.5f);
	for (k = 0; k < n; k++) {
		*now += 0.05f;
		DodGrunt_Move(p, i, *now, 0.05f);
	}
}

static void test_curious(void)
{
	DodGruntPool p;
	int out[8], n;
	float now = 10.0f, d;
	DodGrunt_Init(&p, 11);
	DodGrunt_SpawnScripted(&p, 0, DOD_TEAM_AXIS, 0, 0, 0, 90.0f, 0.0f);	/* free mission soldier */
	DodGrunt_SpawnScripted(&p, 1, DOD_TEAM_AXIS, 0, 300, 0, 90.0f, 0.0f);	/* leashed at 100 */
	DodGrunt_SetParam(&p, 1, DOD_GRUNT_LEASH, 100.0f, 0, 300);
	DodGrunt_Spawn(&p, 2, DOD_TEAM_AXIS, 0, -300, 0, 0, 0.0f, 0);	/* co-op grunt */
	DodGrunt_SpawnScripted(&p, 3, DOD_TEAM_AXIS, 900, 0, 0, 0, 0.0f);	/* the shot lands 100 from it */
	n = DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 1000, 0, now, out, 8);
	assert(n == 4);
	assert(DodGrunt_Curious(&p, 0) == DOD_GRUNT_CURIOUS_WAITING);
	assert(DodGrunt_Curious(&p, 1) == DOD_GRUNT_CURIOUS_WAITING);
	assert(DodGrunt_Curious(&p, 2) == DOD_GRUNT_CURIOUS_NONE);	/* not a script's soldier */
	assert(DodGrunt_Curious(&p, 3) == DOD_GRUNT_CURIOUS_NONE);	/* too near to need a walk */
	/* the first second it stands, turned to the noise */
	run_frames(&p, 0, &now, 0.5f);
	assert(p.x[0] == 0.0f && p.state[0] == DOD_GRUNT_HOLD && !DodGrunt_TakeCuriousWalk(&p, 0));
	run_frames(&p, 0, &now, 1.0f);
	assert(DodGrunt_Curious(&p, 0) == DOD_GRUNT_CURIOUS_WALKING && p.state[0] == DOD_GRUNT_WANDER);
	assert(DodGrunt_TakeCuriousWalk(&p, 0) && !DodGrunt_TakeCuriousWalk(&p, 0));
	assert(p.x[0] > 0.0f && fabsf(p.y[0]) < 1.0f);
	assert(DodGrunt_CheckDue(&p, 0, now + 1.0f));	/* walking: its way is probed */
	/* walks at walking pace (90/s): 750 units is past its 8 s, so it stops on time at about 720 */
	run_frames(&p, 0, &now, 8.0f);
	assert(DodGrunt_Curious(&p, 0) == DOD_GRUNT_CURIOUS_LOOKING && p.state[0] == DOD_GRUNT_HOLD);
	assert(p.x[0] > 650.0f && p.x[0] <= 750.0f + 1.0f);
	d = p.x[0];
	run_frames(&p, 0, &now, 2.0f);
	assert(p.x[0] == d);	/* it stands while it looks about */
	assert(fabsf(fabsf(p.heading[0]) - 35.0f) < 0.5f);	/* left or right of the spot */
	run_frames(&p, 0, &now, 2.5f);
	assert(DodGrunt_Curious(&p, 0) == DOD_GRUNT_CURIOUS_NONE && p.state[0] == DOD_GRUNT_HOLD);
	assert(fabsf(p.heading[0]) < 0.5f && p.x[0] == d);	/* holds there, facing the spot */
	assert(p.stats.curious == 1);

	/* a nearer shot: it walks until 250 short of it */
	n = DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, d + 500.0f, 0, now, out, 8);
	run_frames(&p, 0, &now, 7.0f);
	assert(DodGrunt_Curious(&p, 0) == DOD_GRUNT_CURIOUS_LOOKING);
	assert(fabsf(p.x[0] - (d + 500.0f - DOD_GRUNT_CURIOUS_NEAR)) < 6.0f);

	/* the leashed one stops at its leash edge and looks from there */
	run_frames(&p, 1, &now, 3.0f);
	assert(DodGrunt_Curious(&p, 1) == DOD_GRUNT_CURIOUS_LOOKING);
	{
		const float dx = p.x[1] - 0.0f, dy = p.y[1] - 300.0f;
		assert(dx > 50.0f && dx * dx + dy * dy <= 100.0f * 100.0f + 1.0f);
	}

	/* a sighting while it waits ends it: the look found the shooter */
	DodGrunt_SpawnScripted(&p, 4, DOD_TEAM_AXIS, 0, 2000, 0, 0, 0.0f);
	DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 800, 2000, now, out, 8);
	assert(DodGrunt_Curious(&p, 4) == DOD_GRUNT_CURIOUS_WAITING);
	DodGrunt_Looked(&p, 4, now, 1, 1, 800, 2000, 800, 0);
	assert(DodGrunt_Curious(&p, 4) == DOD_GRUNT_CURIOUS_NONE && p.target[4] == 1);
	/* a script order, or ai_off, ends it too */
	DodGrunt_SpawnScripted(&p, 5, DOD_TEAM_AXIS, 0, 4000, 0, 0, 0.0f);
	DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 800, 4000, now, out, 8);
	assert(DodGrunt_Curious(&p, 5) == DOD_GRUNT_CURIOUS_WAITING);
	DodGrunt_OrderMove(&p, 5, 0, 4100, 0);
	assert(DodGrunt_Curious(&p, 5) == DOD_GRUNT_CURIOUS_NONE);
	DodGrunt_OrderStop(&p, 5);
	DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 800, 4000, now, out, 8);
	assert(DodGrunt_Curious(&p, 5) == DOD_GRUNT_CURIOUS_WAITING);
	DodGrunt_SetAI(&p, 5, 0);
	assert(DodGrunt_Curious(&p, 5) == DOD_GRUNT_CURIOUS_NONE);
	/* told of the enemy by an ally while it walks: it goes after the enemy, not the noise */
	DodGrunt_SpawnScripted(&p, 6, DOD_TEAM_AXIS, 0, 6000, 0, 0, 0.0f);
	DodGrunt_SpawnScripted(&p, 7, DOD_TEAM_AXIS, 100, 6000, 0, 0, 0.0f);
	DodGrunt_HearShot(&p, DOD_TEAM_ALLIES, 900, 6000, now, out, 8);
	run_frames(&p, 6, &now, 1.5f);
	assert(DodGrunt_Curious(&p, 6) == DOD_GRUNT_CURIOUS_WALKING);
	DodGrunt_Looked(&p, 7, now, 1, 1, -500, 6000, 600, 0);
	assert(DodGrunt_ShareEnemy(&p, 7, now, out, 8) >= 1);
	assert(DodGrunt_Curious(&p, 6) == DOD_GRUNT_CURIOUS_NONE && p.target_x[6] == -500.0f);
}

/* MOHAA tether: the leash centre moves with the entity; a soldier left outside goes back in (running when far),
   stops at 0.6 of the radius, and holds; a script walk, ai_off or a gun keep it where it is */
static void test_tether_back(void)
{
	DodGruntPool p;
	float now = 1.0f;
	DodGrunt_Init(&p, 5);
	DodGrunt_SpawnScripted(&p, 0, DOD_TEAM_ALLIES, 0, 0, 0, 0, 0.0f);
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_LEASH, 200.0f, 0, 0);
	assert(!(p.script[0] & DOD_GRUNT_TETHERED));	/* a plain leash does not pull it back */
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_TETHER, 0, 100, 0);
	assert((p.script[0] & DOD_GRUNT_TETHERED) && p.leash_r[0] == 200);
	run_frames(&p, 0, &now, 1.0f);
	assert(p.x[0] == 0.0f);	/* inside: stays put */
	/* the player walks off 1000 units: it runs (more than twice the radius), then walks, then stops inside */
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_TETHER, 0, 1000, 0);
	run_frames(&p, 0, &now, 0.5f);
	assert(p.state[0] == DOD_GRUNT_ADVANCE && p.x[0] > 80.0f && (p.script[0] & DOD_GRUNT_TETHER_BACK));
	run_frames(&p, 0, &now, 6.0f);
	assert(!(p.script[0] & DOD_GRUNT_TETHER_BACK) && p.state[0] == DOD_GRUNT_HOLD);
	assert(p.x[0] >= 1000.0f - 200.0f * DOD_GRUNT_TETHER_IN - 10.0f && p.x[0] < 1000.0f - 100.0f);
	/* within slack of the edge it does not bother */
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_TETHER, 0, p.x[0] + 220.0f, 0);
	now += 0.05f;
	DodGrunt_Move(&p, 0, now, 0.05f);
	assert(!(p.script[0] & DOD_GRUNT_TETHER_BACK));
	/* a script walk wins, and ai_off keeps it still */
	DodGrunt_SetParam(&p, 0, DOD_GRUNT_TETHER, 0, 3000, 0);
	DodGrunt_OrderMove(&p, 0, 0, 0, 0);
	now += 0.05f;
	DodGrunt_Move(&p, 0, now, 0.05f);
	assert(p.heading[0] > 90.0f || p.heading[0] < -90.0f);	/* heads for the walk's point, not the tether */
	DodGrunt_OrderStop(&p, 0);
	DodGrunt_SetAI(&p, 0, 0);
	{
		const float x = p.x[0];
		run_frames(&p, 0, &now, 1.0f);
		assert(p.x[0] == x);
	}
	/* a respawn clears it */
	DodGrunt_SpawnScripted(&p, 0, DOD_TEAM_ALLIES, 0, 0, 0, 0, now);
	assert(!(p.script[0] & (DOD_GRUNT_TETHERED | DOD_GRUNT_TETHER_BACK)));
}

int main(void)
{
	test_count();
	test_grenades();
	test_row_is_small();
	test_look_budget_and_stagger();
	test_dead_never_look();
	test_states();
	test_rusher_runs_to_target_and_stops_close();
	test_rusher_without_target_runs_its_heading();
	test_blocked_stops_and_turns();
	test_move_check_stagger();
	test_shooting();
	test_rand_range();
	test_actor_settings();
	test_script_actor();
	test_turret_gunner();
	test_accuracy_scale();
	test_reset_leash();
	test_share_and_hear();
	test_immune();
	test_turnspeed();
	test_noticescale();
	test_curious();
	test_tether_back();
	printf("dod_grunts_test: ok (row %d bytes, pool %d bytes)\n", DodGrunt_RowBytes(), (int)sizeof(DodGruntPool));
	return 0;
}
