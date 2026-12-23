/* Grunts in the game DLL: one prop edict per grunt, driven from the gamerules Think by the plain arrays in
 * dod_grunts.c. Opt-in: dod_grunts N (default 0) puts N of them in the match, on the side opposite the humans.
 * They sit beside the bots and share nothing with them (no client slot, no weapons, no nav graph).
 *
 *   dod_grunts N        how many (0 off), capped by the pool (DOD_GRUNT_MAX, 56) and the free edicts minus a reserve
 *   dod_grunt_team T    0 opposite the humans (default), 1 Allies, 2 Axis
 *   dod_grunt_rush R    1 run forward and at the enemy (default), 0 wander
 *   dod_grunt_skill S   0-3 shot cadence and accuracy (default 1)
 *   dod_grunt_log L     1 prints a cost line every 10 s while grunts exist (default 1)
 *
 * The body is the side's player model, which a match precaches for its players already. The engine's lean route
 * draws studio props through an allowlist; the film actors' tag (DODGC_FILM_ACTOR_TAG) admits the body and the
 * animation uses the same layering (rifle aim on the upper body, a gait on the legs). */
#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "weapons.h"
#include "monsters.h"
#include "gamerules.h"
#include "dod_runtime.h"
#include "dod_bot.h"
#include "dod_game.h"
#include "dod_mohaa.h"
#include "dod_mohaa_ents.h"
#include "dod_film.h"
#include "dod_weapons.h"
#include "dod_grunts.h"
#include "dod_grenade.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#if defined( __GAMECUBE__ )
/* The PowerPC time base (40.5 MHz), read directly as dod_bot.cpp does: libogc's headers redefine BOOL. */
static inline unsigned long long GruntClock( void )
{
	unsigned int hi, lo, hi2;
	do {
		__asm__ volatile( "mftbu %0" : "=r"( hi ) );
		__asm__ volatile( "mftb %0" : "=r"( lo ) );
		__asm__ volatile( "mftbu %0" : "=r"( hi2 ) );
	} while( hi != hi2 );
	return ( ( (unsigned long long)hi << 32 ) | lo ) * 1000ULL / 40500ULL;	/* microseconds */
}
#else
static inline unsigned long long GruntClock( void ) { return 0; }
#endif

static cvar_t dod_grunts = { "dod_grunts", "0", FCVAR_SERVER };
static cvar_t dod_grunt_team = { "dod_grunt_team", "0", FCVAR_SERVER };
static cvar_t dod_grunt_rush = { "dod_grunt_rush", "1", FCVAR_SERVER };
static cvar_t dod_grunt_skill = { "dod_grunt_skill", "1", FCVAR_SERVER };
static cvar_t dod_grunt_log = { "dod_grunt_log", "1", FCVAR_SERVER };
/* dod_grunt_near D (test aid, default 0 off): a grunt spawns D units in front of the first human it is an enemy of, on clear
 * ground in his sight, instead of at its side's spawn point, so a short run can show the fight. */
static cvar_t dod_grunt_near = { "dod_grunt_near", "0", FCVAR_SERVER };

class CDodGrunt : public CBaseAnimating
{
public:
	int m_slot;
	int m_pose;		/* 0 stand-aim, 1 walk, 2 run, 3 fallen; -1 not set yet */
	int m_gait;		/* legs' sequence under the upper-body aim, 0 none */
	float m_phase;
	virtual int ObjectCaps( void ) { return FCAP_DONT_SAVE; }
	virtual int BloodColor( void ) { return BLOOD_COLOR_RED; }
	virtual int TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType );
};

static DodGruntPool g_pool;
static CDodGrunt *g_ents[DOD_GRUNT_MAX];
static int g_registered;
static float g_next_log;
static int g_alert_logs;	/* alert lines logged this map (GruntTold, GruntHearShot) */
static float g_last_floor[DOD_GRUNT_MAX];	/* the height a grunt last stood on a floor at (it never sinks far below) */
static unsigned long long g_us_total, g_us_max, g_us_frames;
static DodGruntStats g_last_stats;
static float g_last_log_time;

static int GruntLive( int i )
{
	CDodGrunt *e = g_ents[i];
	return e && e->pev && !FNullEnt( e->edict() ) && !e->edict()->free && e->pev->iuser4 == DODGC_FILM_ACTOR_TAG;
}

static void GruntHide( int i )
{
	if( GruntLive( i ) ) {
		g_ents[i]->pev->effects |= EF_NODRAW;
		g_ents[i]->pev->solid = SOLID_NOT;
		g_ents[i]->pev->takedamage = DAMAGE_NO;
	}
	g_pool.state[i] = DOD_GRUNT_FREE;
	g_pool.script[i] = 0;
	g_pool.order[i] = DOD_GRUNT_ORDER_NONE;
}

void DodGrunts_Init( void )
{
	if( !g_registered ) {
		Dod_CvarRegisterKeep( &dod_grunts );
		Dod_CvarRegisterKeep( &dod_grunt_team );
		Dod_CvarRegisterKeep( &dod_grunt_rush );
		Dod_CvarRegisterKeep( &dod_grunt_skill );
		Dod_CvarRegisterKeep( &dod_grunt_log );
		Dod_CvarRegisterKeep( &dod_grunt_near );
		g_registered = 1;
	}
	/* a new map: the old map's entities are gone with it */
	memset( g_ents, 0, sizeof( g_ents ) );
	DodGrunt_Init( &g_pool, (unsigned)( (int)( gpGlobals->time * 1000.0f ) ^ 0x5bd1e995 ) );
	memset( &g_last_stats, 0, sizeof( g_last_stats ) );
	g_next_log = 0.0f;
	g_alert_logs = 0;
	g_us_total = g_us_max = g_us_frames = 0;
	g_last_log_time = 0.0f;
	if( CVAR_GET_FLOAT( "dod_grunts" ) > 0.0f )
		DodGrunts_PrecacheBodies();
}

void DodGrunts_PrecacheBodies( void )
{
	{
		/* A match precaches its players' bodies; do it here too, so a grunts-only side (no player on it) has one. */
		for( int team = DOD_TEAM_ALLIES; team <= DOD_TEAM_AXIS; team++ ) {
			const char *body = DodGC_BodyModelForTeam( (DodTeam)team );
			char path[96];
			if( !body || !body[0] )
				continue;
			snprintf( path, sizeof( path ), "models/player/%s/%s.mdl", body, body );
			PRECACHE_MODEL( (char *)STRING( ALLOC_STRING( path ) ) );
		}
		const DodWeaponDef *d = Dod_ClassWeaponDef( DOD_TEAM_AXIS, DOD_CLASS_RIFLEMAN );
		if( d && d->fire_sound && d->fire_sound[0] )
			PRECACHE_SOUND( (char *)d->fire_sound );
		d = Dod_ClassWeaponDef( DOD_TEAM_ALLIES, DOD_CLASS_RIFLEMAN );
		if( d && d->fire_sound && d->fire_sound[0] )
			PRECACHE_SOUND( (char *)d->fire_sound );
	}
}

int CDodGrunt::TakeDamage( entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType )
{
	(void)pevInflictor;
	if( m_slot < 0 || m_slot >= DOD_GRUNT_MAX || pev->takedamage == DAMAGE_NO )
		return 0;
	/* MOHAA "immune": the kinds of damage a scripted soldier ignores */
	if( g_pool.immune[m_slot] ) {
		int kinds = 0;
		if( bitsDamageType & DMG_BULLET )
			kinds |= DOD_GRUNT_IMMUNE_BULLET;
		if( bitsDamageType & ( DMG_BLAST | DMG_MORTAR ) )
			kinds |= DOD_GRUNT_IMMUNE_EXPLOSION;
		if( bitsDamageType & ( DMG_BURN | DMG_SLOWBURN ) )
			kinds |= DOD_GRUNT_IMMUNE_FIRE;
		if( bitsDamageType & ( DMG_CLUB | DMG_SLASH ) )
			kinds |= DOD_GRUNT_IMMUNE_MELEE;
		if( bitsDamageType & DMG_CRUSH )
			kinds |= DOD_GRUNT_IMMUNE_CRUSH;
		if( bitsDamageType & DMG_FALL )
			kinds |= DOD_GRUNT_IMMUNE_FALL;
		if( kinds && DodGrunt_Immune( &g_pool, m_slot, kinds ) )
			return 0;
	}
	/* Friendly fire does not hurt a grunt: it is fodder for the other side. */
	CBaseEntity *who = pevAttacker ? CBaseEntity::Instance( pevAttacker ) : NULL;
	if( who && who->IsPlayer() && DodGC_PlayerTeam( (CBasePlayer *)who ) == (int)g_pool.team[m_slot] )
		return 0;
	const int killed = DodGrunt_Hurt( &g_pool, m_slot, (int)ceilf( flDamage ), gpGlobals->time );
	pev->health = g_pool.hp[m_slot];
	if( killed ) {
		pev->takedamage = DAMAGE_NO;
		pev->solid = SOLID_NOT;
		m_pose = -1;	/* Think sets the death sequence */
		if( who && who->IsPlayer() )
			( (CBasePlayer *)who )->AddPoints( 1, TRUE );
		else if( who && !strcmp( STRING( who->pev->classname ), "dod_grunt" ) ) {
			static int kill_logs;	/* soldiers of the two sides fighting (MOHAA's campaign), for probe logs */
			if( kill_logs++ < 12 )
				ALERT( at_console, "GRUNT %d (%s) shot by GRUNT %d\n", m_slot,
					g_pool.team[m_slot] == DOD_TEAM_AXIS ? "axis" : "allies", ( (CDodGrunt *)who )->m_slot );
		}
		if( g_pool.script[m_slot] )
			DodGC_MohaaEntityEvent( edict(), "death" );	/* "$guy waittill death" */
	}
	return 1;
}

/* The pose's sequences, set only when the pose changes. */
static void GruntPose( CDodGrunt *e, int pose, int axis )
{
	if( e->m_pose == pose )
		return;
	e->m_pose = pose;
	e->m_gait = 0;
	if( pose == 3 ) {
		/* A death: one of the candidates the body has, picked by the slot. */
		const char *const *names = DodFilm_PoseSequences( DOD_POSE_FALLEN );
		int have[16], n = 0;
		for( int k = 0; names[k] && n < 16; k++ ) {
			int s = e->LookupSequence( names[k] );
			if( s >= 0 )
				have[n++] = s;
		}
		e->pev->sequence = n ? have[( e->m_slot * 7 ) % n] : 0;
		e->ResetSequenceInfo();
		e->m_phase = 0.0f;
		e->pev->controller[2] = e->pev->controller[3] = 0;
		return;
	}
	const char *upper = axis ? "stand_bolt_aim" : "stand_rifle_aim";
	const char *legs = pose == 1 ? "dod_walk" : ( pose == 2 ? "dod_jog" : NULL );
	int u = e->LookupSequence( upper );
	if( u < 0 )
		u = 0;
	if( legs ) {
		int g = e->LookupSequence( legs );
		e->m_gait = g > 0 && g < 0x8000 ? g : 0;
	}
	if( e->m_gait ) {
		e->pev->sequence = e->m_gait;
		e->ResetSequenceInfo();	/* the legs set the pace */
	}
	e->pev->sequence = u;
	if( !e->m_gait )
		e->ResetSequenceInfo();
	/* The gait for the engine, as the film actors send it: controller[2] and the low bits of [3], flagged by bit 7. */
	e->pev->controller[2] = (byte)( e->m_gait & 0xff );
	e->pev->controller[3] = e->m_gait ? (byte)( 0x80 | ( ( e->m_gait >> 8 ) & 0x7f ) ) : 0;
	e->pev->blending[0] = 127;
	e->pev->blending[1] = 127;
}

static CBasePlayer *GruntPlayer( int index )
{
	CBaseEntity *e = UTIL_PlayerByIndex( index );
	if( !e || !e->IsPlayer() || !e->IsAlive() || ( e->pev->flags & FL_NOTARGET ) )
		return NULL;
	return (CBasePlayer *)e;
}

/* A grunt's target: > 0 a player's index, < 0 another grunt (slot -target - 1; MOHAA's campaign, where the
 * Allied friendlies and the Germans fight each other). NULL when it is gone or dead. */
static CBaseEntity *GruntTarget( int target, Vector *aim )
{
	if( target > 0 ) {
		CBasePlayer *pl = GruntPlayer( target );
		if( pl && aim )
			*aim = pl->pev->origin + pl->pev->view_ofs * 0.5f;
		return pl;
	}
	const int j = -target - 1;
	if( target >= 0 || j >= DOD_GRUNT_MAX || !GruntLive( j ) || g_pool.state[j] == DOD_GRUNT_DEAD
	    || g_pool.state[j] == DOD_GRUNT_FREE )
		return NULL;
	if( aim )
		*aim = Vector( g_pool.x[j], g_pool.y[j], g_pool.z[j] + 16.0f );
	return g_ents[j];
}

static int GruntSideForSpawn( void )
{
	const int forced = (int)CVAR_GET_FLOAT( "dod_grunt_team" );
	if( forced == DOD_TEAM_ALLIES || forced == DOD_TEAM_AXIS )
		return forced;
	int allies = 0, axis = 0;
	for( int i = 1; i <= gpGlobals->maxClients; i++ ) {
		CBaseEntity *e = UTIL_PlayerByIndex( i );
		if( !e || !e->IsPlayer() || ( e->pev->flags & FL_FAKECLIENT ) )
			continue;
		const int t = DodGC_PlayerTeam( (CBasePlayer *)e );
		if( t == DOD_TEAM_ALLIES ) allies++;
		else if( t == DOD_TEAM_AXIS ) axis++;
	}
	return allies > axis ? DOD_TEAM_AXIS : ( axis > allies ? DOD_TEAM_ALLIES : DOD_TEAM_AXIS );
}

static int GruntHumans( void )
{
	int n = 0;
	for( int i = 1; i <= gpGlobals->maxClients; i++ ) {
		CBaseEntity *e = UTIL_PlayerByIndex( i );
		if( e && e->IsPlayer() && !( e->pev->flags & FL_FAKECLIENT ) && !( (CBasePlayer *)e )->IsObserver() )
			n++;
	}
	return n;
}

/* Make or reuse grunt i's edict and dress it for its side. NULL when the edicts are short. */
static CDodGrunt *GruntDress( int i, int team )
{
	const char *body = DodGC_BodyModelForTeam( (DodTeam)team );
	char model[96];
	if( !body || !body[0] )
		return NULL;
	snprintf( model, sizeof( model ), "models/player/%s/%s.mdl", body, body );
	CDodGrunt *e = GruntLive( i ) ? g_ents[i] : NULL;
	if( !e ) {
		/* A full edict table hands the game NULL, and GetClassPtr does not survive it. */
		if( NUMBER_OF_ENTITIES() + DOD_GRUNT_EDICT_RESERVE >= gpGlobals->maxEntities )
			return NULL;
		e = GetClassPtr( (CDodGrunt *)NULL );
		if( !e )
			return NULL;
		g_ents[i] = e;
	}
	e->pev->classname = MAKE_STRING( "dod_grunt" );
	e->pev->effects &= ~EF_NODRAW;
	e->pev->movetype = MOVETYPE_NONE;
	e->pev->solid = SOLID_BBOX;
	e->pev->takedamage = DAMAGE_YES;
	e->pev->health = DOD_GRUNT_HEALTH;
	e->pev->iuser4 = DODGC_FILM_ACTOR_TAG;
	SET_MODEL( e->edict(), model );
	UTIL_SetSize( e->pev, Vector( -16, -16, -36 ), Vector( 16, 16, 36 ) );
	e->pev->body = Dod_PlayerBodyValue( body, DOD_CLASS_RIFLEMAN, i + 1 );
	const DodWeaponDef *gun = Dod_ClassWeaponDef( (DodTeam)team, DOD_CLASS_RIFLEMAN );
	e->pev->weaponmodel = gun && gun->player_model && gun->player_model[0] ? MAKE_STRING( gun->player_model ) : 0;
	e->m_slot = i;
	e->m_pose = -1;
	e->m_gait = 0;
	e->m_phase = 0.0f;
	return e;
}

/* Ground under (x, y) between z_top and z_bottom (feet heights), for *feet. A converted MOHAA map keeps its terrain,
 * curved patches and angled detail in maps/<map>.mcol, which the engine sweeps only for boxes (a point trace falls
 * through it to the coarse BSP proxy, or to nothing): so the floor is found with the head hull (32 x 32 x 36, centre
 * 18 above its bottom), and with a line only where that box does not fit (a tight spot). Returns 1 with a floor, 0 when
 * the box fell clear to z_bottom (open air), and -1 when the box starts in something and the line cannot tell what is
 * below: the line misses the mesh, so that is not a drop. */
#define GRUNT_FLOOR_HALF 18.0f	/* head_hull's half height */
static int GruntFindFloor( float x, float y, float z_top, float z_bottom, edict_t *skip, float *feet )
{
	TraceResult tr;
	UTIL_TraceHull( Vector( x, y, z_top + GRUNT_FLOOR_HALF ), Vector( x, y, z_bottom + GRUNT_FLOOR_HALF ), ignore_monsters,
		head_hull, skip, &tr );
	if( !tr.fStartSolid && !tr.fAllSolid ) {
		if( tr.flFraction >= 1.0f )
			return 0;
		*feet = tr.vecEndPos.z - GRUNT_FLOOR_HALF;
		return 1;
	}
	UTIL_TraceLine( Vector( x, y, z_top ), Vector( x, y, z_bottom ), ignore_monsters, skip, &tr );
	if( tr.fStartSolid || tr.flFraction >= 1.0f )
		return -1;
	*feet = tr.vecEndPos.z;
	return 1;
}

/* The floor under a spot: traced from a little above it down, so a spot slightly in the ground or above it both land on
 * the surface. A spot with nothing under it within reach keeps its height. Returns the feet height. */
static float GruntFloor( const Vector &at )
{
	float feet;
	return GruntFindFloor( at.x, at.y, at.z + 48.0f, at.z - 256.0f, NULL, &feet ) > 0 ? feet : at.z;
}

edict_t *DodGrunts_ScriptSpawn( int team, const Vector &origin, float yaw )
{
	const int i = DodGrunt_FreeScriptSlot( &g_pool );
	if( i < 0 )
		return NULL;
	CDodGrunt *e = GruntDress( i, team );
	if( !e )
		return NULL;
	/* a script origin is meant to be on the floor (MOHAA actors stand on their origin, and MOHAA drops them onto it), but
	 * mappers leave them a little above or below the ground, and a standing grunt never looks for the floor again */
	const float feet = GruntFloor( origin );
	DodGrunt_SpawnScripted( &g_pool, i, team, origin.x, origin.y, feet + 36.0f, yaw, gpGlobals->time );
	g_last_floor[i] = feet + 36.0f;
	UTIL_SetOrigin( e->pev, Vector( origin.x, origin.y, feet + 36.0f ) );
	e->pev->angles = Vector( 0, yaw, 0 );
	return e->edict();
}

static int ScriptSlot( edict_t *ed )
{
	CBaseEntity *b = ed && !ed->free ? CBaseEntity::Instance( ed ) : NULL;
	if( !b || !FClassnameIs( ed, "dod_grunt" ) )
		return -1;
	const int i = ( (CDodGrunt *)b )->m_slot;
	if( i < 0 || i >= DOD_GRUNT_MAX || g_ents[i] != b || !g_pool.script[i] )
		return -1;
	return i;
}

int DodGrunts_ScriptRemove( edict_t *ed )
{
	const int i = ScriptSlot( ed );
	if( i < 0 )
		return 0;
	GruntHide( i );
	CDodGrunt *e = g_ents[i];
	g_ents[i] = NULL;	/* the edict goes; a later actor in this slot gets a fresh one (and a fresh serial) */
	UTIL_Remove( e );
	return 1;
}

int DodGrunts_ManTurret( edict_t *ed, float yaw, float arc_half )
{
	const int i = ScriptSlot( ed );
	if( i < 0 )
		return 0;
	DodGrunt_ManTurret( &g_pool, i, yaw, arc_half, DOD_WEAPON_MG42 );
	return 1;
}

int DodGrunts_ScriptOrder( edict_t *ed, int order, const float pos[3] )
{
	const int i = ScriptSlot( ed );
	if( i < 0 )
		return 0;
	switch( order ) {
	case DOD_MOHAA_AI_ON: DodGrunt_SetAI( &g_pool, i, 1 ); break;
	case DOD_MOHAA_AI_OFF: DodGrunt_SetAI( &g_pool, i, 0 ); break;
	case DOD_MOHAA_ATTACK: DodGrunt_SetAttack( &g_pool, i, 1 ); break;
	case DOD_MOHAA_WALKTO: g_pool.cover[i] = DOD_GRUNT_COVER_NONE; DodGrunt_OrderMove( &g_pool, i, pos[0], pos[1], 0 ); break;
	case DOD_MOHAA_RUNTO: g_pool.cover[i] = DOD_GRUNT_COVER_NONE; DodGrunt_OrderMove( &g_pool, i, pos[0], pos[1], 1 ); break;
	case DOD_MOHAA_TURNTO: DodGrunt_Face( &g_pool, i, pos[0], pos[1] ); break;
	case DOD_MOHAA_SIGHT: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_SIGHT_RANGE, pos[0], 0, 0 ); break;
	case DOD_MOHAA_HEARING: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_HEARING, pos[0], 0, 0 ); break;
	case DOD_MOHAA_SHARE: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_SHARE_RANGE, pos[0], 0, 0 ); break;
	case DOD_MOHAA_TURNSPEED: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_TURNSPEED, pos[0], 0, 0 ); break;
	case DOD_MOHAA_NOTICESCALE: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_NOTICESCALE, pos[0], 0, 0 ); break;
	case DOD_MOHAA_IMMUNE: DodGrunt_SetImmune( &g_pool, i, (int)pos[0], pos[1] > 0.0f ); break;
	case DOD_MOHAA_FOV: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_FOV, pos[0], 0, 0 ); break;
	case DOD_MOHAA_LEASH: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_LEASH, pos[0], 0, 0 ); break;
	case DOD_MOHAA_TETHER: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_TETHER, 0, pos[0], pos[1] ); break;
	case DOD_MOHAA_MINDIST: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_MINDIST, pos[0], 0, 0 ); break;
	case DOD_MOHAA_MAXDIST: DodGrunt_SetParam( &g_pool, i, DOD_GRUNT_MAXDIST, pos[0], 0, 0 ); break;
	case DOD_MOHAA_GUN:
		g_pool.gun[i] = pos[0] < 0.0f ? DOD_GRUNT_GUN_NONE : (unsigned char)( (int)pos[0] > 0 ? (int)pos[0] + 1 : 0 );
		break;
	case DOD_MOHAA_ATTACK_STYLE:
		/* a turret's crew stays on the gun: startfiring opens up from it, it never charges */
		if( !( g_pool.script[i] & DOD_GRUNT_TURRET ) )
			DodGrunt_SetAttack( &g_pool, i, pos[0] > 0.0f );
		break;
	case DOD_MOHAA_GRENADES:
		g_pool.grenades[i] = (unsigned char)( pos[0] < 0.0f ? 1 : ( pos[0] > 20.0f ? 21 : (int)pos[0] + 1 ));
		break;
	case DOD_MOHAA_ACCURACY:
		g_pool.accuracy[i] = (unsigned char)( pos[0] < 0.0f ? 1 : ( pos[0] > 100.0f ? 101 : (int)pos[0] + 1 ));
		break;
	case DOD_MOHAA_TURRET: {
		float gun[4];
		const float from[3] = { g_pool.x[i], g_pool.y[i], g_pool.z[i] };
		if( DodGC_MohaaTurretNear( from, 160.0f, gun, ed ) )
			DodGrunt_ManTurret( &g_pool, i, gun[2], gun[3], DOD_WEAPON_MG42 );
		break;
	}
	case DOD_MOHAA_DISGUISE:
		if( pos[0] > 0.0f )
			g_pool.script[i] |= DOD_GRUNT_HEED_DISGUISE;
		else
			g_pool.script[i] &= (unsigned char)~DOD_GRUNT_HEED_DISGUISE;
		break;
	case DOD_MOHAA_PATROLTO:
		g_pool.cover[i] = DOD_GRUNT_COVER_NONE;
		DodGrunt_OrderMove( &g_pool, i, pos[0], pos[1], 0 );
		g_pool.script[i] |= DOD_GRUNT_SOFT_ORDER;
		break;
	default: DodGrunt_OrderStop( &g_pool, i ); break;
	}
	return 1;
}

int DodGrunts_ProbeGather( int team, const float at[3], float radius, int most )
{
	int moved = 0, n = 0;
	for( int i = 0; i < DOD_GRUNT_MAX; i++ )
		if( GruntLive( i ) && g_pool.team[i] == team && g_pool.state[i] != DOD_GRUNT_DEAD
		    && g_pool.state[i] != DOD_GRUNT_FREE && !( g_pool.script[i] & DOD_GRUNT_AI_OFF ))
			n++;
	if( most > 0 && n > most )
		n = most;
	for( int i = 0; i < DOD_GRUNT_MAX && moved < n; i++ ) {
		if( !GruntLive( i ) || g_pool.team[i] != team || g_pool.state[i] == DOD_GRUNT_DEAD
		    || g_pool.state[i] == DOD_GRUNT_FREE || ( g_pool.script[i] & DOD_GRUNT_AI_OFF ))
			continue;
		const float a = 6.2831853f * (float)moved / (float)n;
		Vector to( at[0] + cosf( a ) * radius, at[1] + sinf( a ) * radius, at[2] + 16.0f );
		TraceResult tr;
		UTIL_TraceHull( to, to - Vector( 0, 0, 256 ), ignore_monsters, human_hull, g_ents[i]->edict(), &tr );
		if( !tr.fStartSolid )
			to = tr.vecEndPos;
		g_pool.x[i] = to.x;
		g_pool.y[i] = to.y;
		g_pool.z[i] = to.z;
		g_last_floor[i] = to.z;
		g_pool.order[i] = DOD_GRUNT_ORDER_NONE;
		UTIL_SetOrigin( g_ents[i]->pev, to );
		moved++;
	}
	return moved;
}

/* Put grunt i into the world: make or reuse its edict, place it at a spawn point of its side. */
static bool GruntSpawn( int i, int team )
{
	Vector origin;
	float yaw;
	if( !DodGC_TeamSpawnPoint( (DodTeam)team, &origin, &yaw ) )
		return false;
	const float near_d = CVAR_GET_FLOAT( "dod_grunt_near" );
	bool placed = near_d <= 0.0f;
	if( near_d > 0.0f ) {
		for( int k = 1; k <= gpGlobals->maxClients; k++ ) {
			CBasePlayer *pl = GruntPlayer( k );
			if( !pl || ( pl->pev->flags & FL_FAKECLIENT ) || DodGC_PlayerTeam( pl ) == team )
				continue;
			UTIL_MakeVectors( pl->pev->v_angle );
			Vector fwd = gpGlobals->v_forward;
			fwd.z = 0.0f;
			fwd = fwd.Normalize();
			/* a few tries at a clear spot in his sight */
			for( int attempt = 0; attempt < 10; attempt++ ) {
				const Vector spot = pl->pev->origin + fwd * ( near_d * RANDOM_FLOAT( 0.6f, 1.2f ) ) + gpGlobals->v_right * RANDOM_FLOAT( -300.0f, 300.0f );
				TraceResult tr;
				UTIL_TraceLine( spot + Vector( 0, 0, 64 ), spot - Vector( 0, 0, 300 ), ignore_monsters, NULL, &tr );
				if( tr.fStartSolid || tr.flFraction >= 1.0f )
					continue;
				const Vector at = tr.vecEndPos;
				UTIL_TraceLine( pl->pev->origin + pl->pev->view_ofs, at + Vector( 0, 0, 40 ), ignore_monsters, pl->edict(), &tr );
				if( tr.flFraction < 1.0f )
					continue;	/* not in his sight */
				origin = at;
				yaw = UTIL_VecToYaw( pl->pev->origin - at );
				placed = true;
				break;
			}
			break;
		}
	}
	if( !placed )
		return false;	/* dod_grunt_near: wait until a human has a clear spot in front of him */
	if( near_d <= 0.0f ) {
		/* a spread around the spawn so a wave does not stand in one spot */
		origin.x += RANDOM_FLOAT( -64.0f, 64.0f );
		origin.y += RANDOM_FLOAT( -64.0f, 64.0f );
		/* a spawn point's origin is a player's centre, 36 above the floor (MOHAA's are on it): stand on the floor */
		origin.z = GruntFloor( origin );
	}
	CDodGrunt *e = GruntDress( i, team );
	if( !e )
		return false;
	DodGrunt_Spawn( &g_pool, i, team, origin.x, origin.y, origin.z + 36.0f, yaw, gpGlobals->time,
		(int)CVAR_GET_FLOAT( "dod_grunt_rush" ) != 0 );
	UTIL_SetOrigin( e->pev, Vector( origin.x, origin.y, origin.z + 36.0f ) );
	g_last_floor[i] = origin.z + 36.0f;
	e->pev->angles = Vector( 0, yaw, 0 );
	return true;
}

/* A look: the nearest living player of the other side that is in front of the grunt and in plain sight. */
static int GruntMohaaCampaign( void )
{
	const char *gamedir = CVAR_GET_STRING( "gamedir" );
	return gamedir && !strcmp( gamedir, "mohaa" ) && !g_pGameRules->IsMultiplayer();
}

/* keep the CANDS nearest look candidates, nearest first */
static void GruntLookCandidate( int *cand, float *cand_d2, Vector *cand_pos, int *n, int who, float d2, const Vector &pos )
{
	int k = *n < 3 ? (*n)++ : 2;
	while( k > 0 && cand_d2[k - 1] > d2 ) {
		cand[k] = cand[k - 1];
		cand_d2[k] = cand_d2[k - 1];
		cand_pos[k] = cand_pos[k - 1];
		k--;
	}
	cand[k] = who;
	cand_d2[k] = d2;
	cand_pos[k] = pos;
}

static void GruntLook( int i, int rush )
{
	CDodGrunt *e = g_ents[i];
	const Vector eye( g_pool.x[i], g_pool.y[i], g_pool.z[i] + 24.0f );
	/* the three nearest enemies in view or earshot: the nearest one in sight is the target (the very nearest is
	 * often behind a wall, and then a soldier with a clear shot at the next one never fired) */
	enum { CANDS = 3 };
	int cand[CANDS] = { 0, 0, 0 }, ncand = 0;
	float cand_d2[CANDS];
	Vector cand_pos[CANDS];
	int best = 0;
	const float sight = DodGrunt_SightRange( &g_pool, i );
	const float hearing = DodGrunt_HearingRange( &g_pool, i );
	const float fov_cos = DodGrunt_FovCos( &g_pool, i );
	float best_d2 = sight * sight;
	Vector best_pos;
	const float fwd = DodGrunt_LookYaw( &g_pool, i ) * 0.017453293f;	/* a turret's crew watches the gun's arc */
	for( int k = 1; k <= gpGlobals->maxClients; k++ ) {
		CBasePlayer *pl = GruntPlayer( k );
		if( !pl )
			continue;
		int t = DodGC_PlayerTeam( pl );
		/* MOHAA's campaign runs on the single-player rules, where the player joins no side: they are always the
		 * Allies, so the mission's Germans fight them (before this no soldier ever fired on m1l1) */
		if( t != DOD_TEAM_ALLIES && t != DOD_TEAM_AXIS && GruntMohaaCampaign() )
			t = DOD_TEAM_ALLIES;
		if( ( t != DOD_TEAM_ALLIES && t != DOD_TEAM_AXIS ) || t == (int)g_pool.team[i] )
			continue;
		/* MOHAA disguise: a soldier that heeds it lets the disguised player pass */
		if( ( g_pool.script[i] & DOD_GRUNT_HEED_DISGUISE ) && DodGC_MohaaPlayerDisguised() )
			continue;
		const Vector d = pl->pev->origin - eye;
		const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
		if( d2 >= best_d2 || ( ncand == CANDS && d2 >= cand_d2[CANDS - 1] ))
			continue;
		/* in front (the actor's field of view, about 70 degrees each side by default), or near enough to hear */
		const float dot = ( d.x * cosf( fwd ) + d.y * sinf( fwd ) );
		if( d2 > hearing * hearing && dot < fov_cos * sqrtf( d2 ) )
			continue;
		GruntLookCandidate( cand, cand_d2, cand_pos, &ncand, k, d2, pl->pev->origin );
	}
	/* MOHAA's campaign: the other side's soldiers are enemies too (a scripted one switched off is left alone, so a
	 * cutscene's cast is not shot down before its scene) */
	if( GruntMohaaCampaign() ) {
		for( int j = 0; j < DOD_GRUNT_MAX; j++ ) {
			if( j == i || !GruntLive( j ) || g_pool.state[j] == DOD_GRUNT_DEAD || g_pool.state[j] == DOD_GRUNT_FREE )
				continue;
			if( g_pool.team[j] == g_pool.team[i] || ( g_pool.team[j] != DOD_TEAM_ALLIES && g_pool.team[j] != DOD_TEAM_AXIS ))
				continue;
			if( g_pool.script[j] & DOD_GRUNT_AI_OFF )
				continue;
			const Vector d( g_pool.x[j] - eye.x, g_pool.y[j] - eye.y, g_pool.z[j] + 16.0f - eye.z );
			const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
			if( d2 >= best_d2 || ( ncand == CANDS && d2 >= cand_d2[CANDS - 1] ))
				continue;
			const float dot = ( d.x * cosf( fwd ) + d.y * sinf( fwd ) );
			if( d2 > hearing * hearing && dot < fov_cos * sqrtf( d2 ) )
				continue;
			GruntLookCandidate( cand, cand_d2, cand_pos, &ncand, -( j + 1 ), d2, Vector( g_pool.x[j], g_pool.y[j], g_pool.z[j] ));
		}
	}
	TraceResult tr;
	int visible = 0;
	Vector aim;
	for( int c = 0; c < ncand && !visible; c++ ) {
		CBaseEntity *who = GruntTarget( cand[c], &aim );
		if( !who )
			continue;
		UTIL_TraceLine( eye, aim, ignore_monsters, e->edict(), &tr );
		visible = tr.flFraction >= 1.0f || tr.pHit == who->edict();
		if( !visible ) {
			/* a second line, eye to head height: a soldier at a window often has its first line cut by the frame or
			 * sill of the merged detail walls (m3l2's defenders), where retail's sight still sees through */
			TraceResult tr2;
			UTIL_TraceLine( eye + Vector( 0, 0, 8 ), aim + Vector( 0, 0, 20 ), ignore_monsters, e->edict(), &tr2 );
			if( tr2.flFraction >= 1.0f || tr2.pHit == who->edict() ) {
				visible = 1;
				tr = tr2;
			}
		}
		if( visible || c == 0 ) {
			best = cand[c];
			best_d2 = cand_d2[c];
			best_pos = cand_pos[c];
		}
	}
	if( CVAR_GET_FLOAT( "dod_grunt_log" ) > 1.0f && best ) {
		static int look_logs;
		if( look_logs++ < 60 )
			ALERT( at_console, "GRUNT %d (%s, script %d, state %d) sees %s %d at %.0f: %s (%.2f %s, eye %.0f %.0f %.0f)\n", i,
				g_pool.team[i] == DOD_TEAM_AXIS ? "axis" : "allies", g_pool.script[i], g_pool.state[i],
				best > 0 ? "player" : "GRUNT", best > 0 ? best : -best - 1, sqrtf( best_d2 ), visible ? "in sight" : "blocked",
				tr.flFraction, tr.pHit ? STRING( tr.pHit->v.classname ) : "-", eye.x, eye.y, eye.z );
	}
	if( !best ) {
		DodGrunt_Looked( &g_pool, i, gpGlobals->time, 0, 0, 0, 0, 0, rush );
		return;
	}
	DodGrunt_Looked( &g_pool, i, gpGlobals->time, visible, best, best_pos.x, best_pos.y, sqrtf( best_d2 ), rush );
}

/* Alerting each other (MOHAA enemysharerange and gunfire, dod_grunts.c): the soldiers told get their alarm as a
 * first sight would (a patrol stops, alarmthread runs). Logged for probe runs, a few lines a map. */

static void GruntTold( int j, const char *how, int from )
{
	if( g_pool.script[j] && g_ents[j] )
		DodGC_MohaaActorAlerted( g_ents[j]->edict() );
	if( g_alert_logs < 24 || CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f ) {
		g_alert_logs++;
		const char *name = g_ents[j] && g_ents[j]->pev->targetname ? STRING( g_ents[j]->pev->targetname ) : NULL;
		ALERT( at_console, "GRUNT %d%s%s (%s) %s %d, turns to %.0f %.0f\n", j, name && *name ? " $" : "", name ? name : "",
			g_pool.team[j] == DOD_TEAM_AXIS ? "axis" : "allies", how, from, g_pool.target_x[j], g_pool.target_y[j] );
	}
}

static void GruntShareEnemy( int i )
{
	int out[DOD_GRUNT_MAX];
	const int n = DodGrunt_ShareEnemy( &g_pool, i, gpGlobals->time, out, DOD_GRUNT_MAX );
	for( int k = 0; k < n; k++ )
		GruntTold( out[k], "hears of the enemy from GRUNT", i );
}

/* A shot at `from` by someone of `team` (0 none): the free soldiers of the other sides in earshot turn to it. */
static void GruntHearShot( int team, const Vector &from, int shooter )
{
	int out[DOD_GRUNT_MAX];
	if( !g_pool.cap )
		return;
	const int n = DodGrunt_HearShot( &g_pool, team, from.x, from.y, gpGlobals->time, out, DOD_GRUNT_MAX );
	for( int k = 0; k < n; k++ ) {
		/* turned, not told: the soldier's own look decides whether it fights; only the log names it */
		const int j = out[k];
		if( g_alert_logs < 24 || CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f ) {
			g_alert_logs++;
			const char *name = g_ents[j] && g_ents[j]->pev->targetname ? STRING( g_ents[j]->pev->targetname ) : NULL;
			ALERT( at_console, "GRUNT %d%s%s (%s) hears a shot from %s %d at %.0f %.0f, turns to it\n", j,
				name && *name ? " $" : "", name ? name : "", g_pool.team[j] == DOD_TEAM_AXIS ? "axis" : "allies",
				shooter > 0 ? "player" : "GRUNT", shooter > 0 ? shooter : -shooter - 1, from.x, from.y );
		}
	}
}

void DodGrunts_HeardShot( edict_t *shooter )
{
	CBaseEntity *pe = shooter ? CBaseEntity::Instance( shooter ) : NULL;
	if( !pe || !pe->IsPlayer() || !g_pool.cap )
		return;
	int t = DodGC_PlayerTeam( (CBasePlayer *)pe );
	if( t != DOD_TEAM_ALLIES && t != DOD_TEAM_AXIS && GruntMohaaCampaign() )
		t = DOD_TEAM_ALLIES;	/* the campaign player is the Allies (GruntLook) */
	GruntHearShot( t == DOD_TEAM_ALLIES || t == DOD_TEAM_AXIS ? t : 0, pe->pev->origin, ENTINDEX( shooter ));
}

/* A MOHAA soldier in a fight takes cover: every few seconds, one with AI on, an enemy seen in the last few seconds
 * and no order of its own runs to the nearest free cover path node (Dod_MohaaCoverSpot) and fights from there.
 * attackplayer soldiers charge instead, as in retail. */
static void GruntCover( int i, float now )
{
	const unsigned char s = g_pool.script[i];
	float from[3], enemy[3], spot[3];
	if( !s || ( s & ( DOD_GRUNT_AI_OFF | DOD_GRUNT_ATTACK | DOD_GRUNT_TURRET ) ) || g_pool.state[i] == DOD_GRUNT_DEAD )
		return;
	if( g_pool.order[i] != DOD_GRUNT_ORDER_NONE || now < g_pool.turn_at[i] )
		return;
	if( now - g_pool.target_seen[i] > 3.0f ) {
		g_pool.cover[i] = DOD_GRUNT_COVER_NONE;	/* the fight moved on: pick fresh cover next time */
		return;
	}
	g_pool.turn_at[i] = now + 8.0f;
	if( g_pool.cover[i] == DOD_GRUNT_COVER_HELD ) {
		const float dx = g_pool.target_x[i] - g_pool.x[i], dy = g_pool.target_y[i] - g_pool.y[i];
		if( dx * dx + dy * dy > 200.0f * 200.0f )
			return;	/* still a good spot */
	}
	from[0] = g_pool.x[i]; from[1] = g_pool.y[i]; from[2] = g_pool.z[i] - 36.0f;
	enemy[0] = g_pool.target_x[i]; enemy[1] = g_pool.target_y[i]; enemy[2] = from[2];
	if( !Dod_MohaaCoverSpot( i + 1, from, enemy, spot ) ) {
		g_pool.turn_at[i] = now + 4.0f;
		return;
	}
	DodGrunt_OrderMove( &g_pool, i, spot[0], spot[1], 1 );
	g_pool.cover[i] = DOD_GRUNT_COVER_MOVING;
	if( CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f )
		ALERT( at_console, "GRUNT %d takes cover at %.0f %.0f\n", i, spot[0], spot[1] );
}

static void GruntShootRound( int i, CDodGrunt *e, CBaseEntity *pl, const Vector &from, const Vector &aim,
	const Vector &dir, float dist, int skill, const DodWeaponDef *gun );

/* Soldiers run from live grenades (anyone's) that land near them: four times a second, each grenade, each soldier
 * within DOD_GRUNT_GRENADE_FLEE that is free to move (no script walk out, not on a gun) runs 360 units straight away.
 * The run is its own move, like taking cover, so no "movedone" goes to a script. */
static void GruntFleeGrenades( float now )
{
	static float next_scan;
	static int diag_logs;
	if( now < next_scan )
		return;
	next_scan = now + 0.25f;
	CBaseEntity *g = NULL;
	int fled = 0;
	while(( g = UTIL_FindEntityByClassname( g, "grenade" )) != NULL ) {
		if( g_pool.stats.grenades <= 2 && diag_logs < 24 ) {	/* the first throws' flight, for probe logs */
			diag_logs++;
			ALERT( at_console, "grenade %d at %.0f %.0f %.0f vel %.0f fuse %.1f magic %d think %.1f\n", ENTINDEX( g->edict() ),
				g->pev->origin.x, g->pev->origin.y, g->pev->origin.z, g->pev->velocity.Length(), g->pev->dmgtime - now,
				g->pev->iuser3 == (int)DODGC_GRENADE_MAGIC, g->pev->nextthink - now );
		}
		if( g->pev->iuser3 != (int)DODGC_GRENADE_MAGIC || g->pev->dmgtime - now > 2.5f )
			continue;	/* still in the air early on: wait until it has come down */
		for( int i = 0; i < DOD_GRUNT_MAX; i++ ) {
			if( !GruntLive( i ) || g_pool.state[i] == DOD_GRUNT_DEAD || g_pool.state[i] == DOD_GRUNT_FREE )
				continue;
			if( g_pool.script[i] & ( DOD_GRUNT_AI_OFF | DOD_GRUNT_TURRET ))
				continue;
			if( g_pool.cover[i] == DOD_GRUNT_COVER_MOVING && g_pool.order[i] != DOD_GRUNT_ORDER_NONE )
				continue;	/* already on its way (from this grenade or to cover) */
			if( g_pool.order[i] != DOD_GRUNT_ORDER_NONE && g_pool.cover[i] == DOD_GRUNT_COVER_NONE
			    && !( g_pool.script[i] & DOD_GRUNT_SOFT_ORDER ))
				continue;	/* a script's walk: the script must get its movedone */
			const float dx = g_pool.x[i] - g->pev->origin.x, dy = g_pool.y[i] - g->pev->origin.y;
			if( dx * dx + dy * dy > DOD_GRUNT_GRENADE_FLEE * DOD_GRUNT_GRENADE_FLEE )
				continue;
			float spot[2];
			DodGrunt_FleeSpot( g_pool.x[i], g_pool.y[i], g->pev->origin.x, g->pev->origin.y, 360.0f, spot );
			g_pool.script[i] &= (unsigned char)~DOD_GRUNT_SOFT_ORDER;
			DodGrunt_OrderMove( &g_pool, i, spot[0], spot[1], 1 );
			g_pool.cover[i] = DOD_GRUNT_COVER_MOVING;
			g_pool.stats.flees++;
			if( fled++ < 2 && ( CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f || g_pool.stats.flees <= 8 ))
				ALERT( at_console, "GRUNT %d runs from a grenade\n", i );
		}
	}
}

static void GruntShoot( int i )
{
	CDodGrunt *e = g_ents[i];
	Vector aim;
	CBaseEntity *pl = GruntTarget( g_pool.target[i], &aim );
	if( !pl ) {
		g_pool.target[i] = 0;
		return;
	}
	const int skill = (int)CVAR_GET_FLOAT( "dod_grunt_skill" );
	const Vector from( g_pool.x[i], g_pool.y[i], g_pool.z[i] + 24.0f );
	const Vector dir = ( aim - from ).Normalize();
	const float dist = ( aim - from ).Length();
	if( g_pool.gun[i] == DOD_GRUNT_GUN_NONE )
		return;	/* MOHAA "gun none": an unarmed prisoner or friend */
	const DodWeaponDef *gun = g_pool.gun[i] ? Dod_GetWeaponDef( (DodWeaponId)( g_pool.gun[i] - 1 ) )
		: Dod_ClassWeaponDef( (DodTeam)g_pool.team[i], DOD_CLASS_RIFLEMAN );
	if( !gun )
		gun = Dod_ClassWeaponDef( (DodTeam)g_pool.team[i], DOD_CLASS_RIFLEMAN );
	/* a turret crew's MG42 sounds as retail's (the map's mg42_gun_snd_fire alias); else the DoD gun's sound */
	const int retail_sound = ( g_pool.script[i] & DOD_GRUNT_TURRET ) && GruntMohaaCampaign()
		&& Dod_MohaaEntitySound( DodGC_MohaaEntityId( e->edict() ), "mg42_gun_snd_fire" );
	if( !retail_sound && gun && gun->fire_sound && gun->fire_sound[0] )
		EMIT_SOUND_DYN( e->edict(), CHAN_WEAPON, gun->fire_sound, 1.0f, ATTN_NORM, 0, 100 );
	if( GruntMohaaCampaign() )
		GruntHearShot( g_pool.team[i], from, -( i + 1 ));
	/* now and then a grenade instead of a shot, lobbed to land where the enemy stands */
	if( GruntMohaaCampaign() && DodGrunt_TakeGrenadeThrow( &g_pool, i, dist, gpGlobals->time, DodGrunt_Rand( &g_pool ))) {
		const float src[3] = { from.x, from.y, from.z + 24.0f };
		const float dst[3] = { pl->pev->origin.x, pl->pev->origin.y, pl->pev->origin.z - 24.0f };
		float vel[3];
		/* CGrenade::ShootTimed flies the grenade at half gravity */
		DodGrunt_ThrowVelocity( src, dst, CVAR_GET_FLOAT( "sv_gravity" ) * 0.5f, vel );
		if( DodGrenade_ThrowFrom( e->pev, g_pool.team[i], Vector( src[0], src[1], src[2] ), Vector( vel[0], vel[1], vel[2] )) ) {
			g_pool.stats.grenades++;
			if( CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f || g_pool.stats.grenades <= 8 )
				ALERT( at_console, "GRUNT %d throws a grenade %.0f units, at %.0f %.0f %.0f\n", i, dist, dst[0], dst[1], dst[2] );
			return;
		}
	}
	/* a turret's MG42 fires a short burst each time: two rounds, each rolled on its own */
	const int rounds = ( g_pool.script[i] & DOD_GRUNT_TURRET ) ? 2 : 1;
	for( int round = 0; round < rounds; round++ )
	{
		GruntShootRound( i, e, pl, from, aim, dir, dist, skill, gun );
	}
}

static void GruntShootRound( int i, CDodGrunt *e, CBaseEntity *pl, const Vector &from, const Vector &aim,
	const Vector &dir, float dist, int skill, const DodWeaponDef *gun )
{
	{
		float roll = DodGrunt_Rand( &g_pool );
		/* MOHAA's campaign: soldiers miss more, by difficulty (one hit a second killed an idle player) */
		if( GruntMohaaCampaign() && pl->IsPlayer() )
			roll /= DodGrunt_CampaignHitScale( (int)CVAR_GET_FLOAT( "skill" ) );
		roll /= DodGrunt_AccuracyScale( &g_pool, i );	/* MOHAA "accuracy": 1 at 50 or when unset */
		if( !DodGrunt_ShotHits( dist, skill, roll ) )
			return;
	}
	TraceResult tr;
	UTIL_TraceLine( from, aim + dir * 8.0f, dont_ignore_monsters, e->edict(), &tr );
	/* a soldier's body is not solid to traces (SOLID_NOT props): a shot at one hits if nothing solid is in the way */
	const int at_soldier = !pl->IsPlayer() && tr.flFraction >= 1.0f;
	if( tr.pHit != pl->edict() && !at_soldier ) {
		static int miss_logs;
		if( miss_logs++ < 8 )
			ALERT( at_console, "GRUNT %d shot missed its man: hit %s (fraction %.2f of %.0f), target at %.0f %.0f %.0f solid %d movetype %d\n", i,
				tr.pHit ? STRING( tr.pHit->v.classname ) : "nothing", tr.flFraction, dist,
				pl->pev->origin.x, pl->pev->origin.y, pl->pev->origin.z, (int)pl->pev->solid, (int)pl->pev->movetype );
		return;	/* something stepped in between */
	}
	g_pool.stats.hits++;
	ClearMultiDamage();
	float damage = ( gun ? gun->damage : 30.0f ) * 0.6f;
	if( GruntMohaaCampaign() && pl->IsPlayer() ) {
		/* MOHAA's campaign scales soldiers' shots at the player by difficulty: two rifle hits (51 each) killed the
		 * player in the m1l1 ambush. Easy, medium, hard take about 15, 23, 31 a hit. */
		const float level = CVAR_GET_FLOAT( "skill" );
		damage *= level <= 1.0f ? 0.3f : ( level >= 3.0f ? 0.6f : 0.45f );
	}
	if( !pl->IsPlayer() ) {
		static int hit_logs;	/* soldiers of the two sides fighting (MOHAA's campaign), for probe logs */
		if( hit_logs++ < 16 )
			ALERT( at_console, "GRUNT %d hits GRUNT %d (%.0f damage, %.0f units)\n", i, -g_pool.target[i] - 1, damage, dist );
	}
	pl->TraceAttack( e->pev, damage, dir, &tr, DMG_BULLET | DMG_NEVERGIB );
	ApplyMultiDamage( e->pev, e->pev );
}

/* The world check for the next stretch of travel: one hull trace along the heading, and the floor under the new spot. */
static void GruntCheck( int i )
{
	CDodGrunt *e = g_ents[i];
	const float r = g_pool.heading[i] * 0.017453293f;
	const float ahead = DodGrunt_ProbeDistance( &g_pool, i );
	const Vector from( g_pool.x[i], g_pool.y[i], g_pool.z[i] );
	const Vector to = from + Vector( cosf( r ) * ahead, sinf( r ) * ahead, 0 );
	TraceResult tr;
	UTIL_TraceHull( from, to, dont_ignore_monsters, head_hull, e->edict(), &tr );
	const int clear = !tr.fStartSolid && tr.flFraction >= 1.0f;
	DodGrunt_MoveChecked( &g_pool, i, clear );
	/* The floor under where it stands now: it follows slopes in steps. Traced from the top of the head, so ground that
	 * rose above the feet (walking up a hill) is still found instead of starting the trace inside it. */
	float feet;
	g_pool.stats.floor_traces++;
	const int floor = GruntFindFloor( from.x, from.y, from.z, from.z - 132.0f, e->edict(), &feet );
	if( floor < 0 )
		return;	/* wedged: keep the height, as before */
	if( floor > 0 ) {
		const float want = feet + 36.0f;
		const float dz = want - g_pool.z[i];
		g_pool.z[i] += dz > 18.0f ? 18.0f : ( dz < -18.0f ? -18.0f : dz );	/* 120 units a second */
	} else {
		/* a drop: let it fall to the next floor, but never into the void under the map (a soldier that walked off
		 * every floor stops sinking 512 units below its last floor) */
		if( g_pool.z[i] - 6.0f > g_last_floor[i] - 512.0f )
			g_pool.z[i] -= 6.0f;
		return;
	}
	g_last_floor[i] = g_pool.z[i];
}

static void GruntLogCost( int live )
{
	if( (int)CVAR_GET_FLOAT( "dod_grunt_log" ) == 0 || gpGlobals->time < g_next_log )
		return;
	const float dt = gpGlobals->time - g_last_log_time;
	g_next_log = gpGlobals->time + 10.0f;
	if( g_last_log_time > 0.0f && dt > 0.5f && g_us_frames > 0 ) {
		const DodGruntStats &s = g_pool.stats;
		const DodGruntStats &o = g_last_stats;
		ALERT( at_console, "GRUNT cost: %d live of %d, frame avg %llu us max %llu us (console time), per s: looks %.1f move %.1f floor %.1f shots %.1f hits %.1f deferred %.1f, edicts %d of %d, row %d B\n",
			live, g_pool.cap, g_us_total / g_us_frames, g_us_max, ( s.looks - o.looks ) / dt,
			( s.move_traces - o.move_traces ) / dt, ( s.floor_traces - o.floor_traces ) / dt, ( s.shots - o.shots ) / dt,
			( s.hits - o.hits ) / dt, ( s.deferred - o.deferred ) / dt, NUMBER_OF_ENTITIES(), gpGlobals->maxEntities,
			DodGrunt_RowBytes() );
	}
	g_last_stats = g_pool.stats;
	g_last_log_time = gpGlobals->time;
	g_us_total = g_us_max = g_us_frames = 0;
}

void DodGrunts_Think( void )
{
	/* MOHAA: firing ends a disguise (retail's soldiers then see the player for who they are) */
	if( DodGC_MohaaPlayerDisguised() ) {
		for( int k = 1; k <= gpGlobals->maxClients; k++ ) {
			CBaseEntity *pe = UTIL_PlayerByIndex( k );
			if( pe && pe->IsPlayer() && ( pe->pev->button & IN_ATTACK ) ) {
				DodGC_MohaaDisguiseBlown( pe->edict() );
				break;
			}
		}
	}
	const int requested = (int)CVAR_GET_FLOAT( "dod_grunts" );
	if( requested <= 0 && g_pool.cap == 0 )
		return;	/* off, and nothing ever spawned: costs this one test per frame */
	const unsigned long long t0 = GruntClock();
	const float now = gpGlobals->time;
	const float dt = gpGlobals->frametime;
	int live = 0, in_use = 0;
	for( int i = 0; i < DOD_GRUNT_MAX; i++ )
		if( g_pool.state[i] != DOD_GRUNT_FREE )
			in_use++;
	/* Edicts the grunts hold are not free for the target count: add them back. */
	const int free_edicts = gpGlobals->maxEntities - NUMBER_OF_ENTITIES() + in_use;
	int want = Dod_GruntTargetCount( requested, free_edicts );
	if( !GruntHumans() )
		want = 0;	/* like the bots: nobody to fight, nobody here */
	/* grow one grunt a frame; shrink by hiding the highest slots */
	int spawned_this_frame = 0;
	for( int i = 0; i < DOD_GRUNT_MAX; i++ ) {
		if( g_pool.script[i] )
			continue;	/* a mission's actor: the script owns it, not the dod_grunts count */
		if( i >= want ) {
			if( g_pool.state[i] != DOD_GRUNT_FREE )
				GruntHide( i );
			continue;
		}
		if( g_pool.state[i] == DOD_GRUNT_FREE && !spawned_this_frame ) {
			if( GruntSpawn( i, GruntSideForSpawn() ) )
				spawned_this_frame = 1;
		} else if( DodGrunt_RespawnDue( &g_pool, i, now ) && !spawned_this_frame ) {
			g_pool.stats.respawns++;
			if( GruntSpawn( i, GruntSideForSpawn() ) )
				spawned_this_frame = 1;
		}
	}
	const int rush = (int)CVAR_GET_FLOAT( "dod_grunt_rush" ) != 0;
	int due[DOD_GRUNT_SENSE_BUDGET];
	const int n = DodGrunt_DueLooks( &g_pool, now, DOD_GRUNT_SENSE_BUDGET, due );
	for( int k = 0; k < n; k++ )
		if( GruntLive( due[k] ) ) {
			const int had = g_pool.target[due[k]];
			GruntLook( due[k], rush );
			/* a mission soldier's first sight of an enemy: its patrol ends, its alarm goes (MOHAA alarmthread) */
			if( !had && g_pool.target[due[k]] && g_pool.script[due[k]] )
				DodGC_MohaaActorAlerted( g_ents[due[k]]->edict() );
			/* and its allies nearby hear of the enemy (MOHAA enemysharerange) */
			if( !had && g_pool.target[due[k]] && GruntMohaaCampaign() )
				GruntShareEnemy( due[k] );
		}
	GruntFleeGrenades( now );
	for( int i = 0; i < DOD_GRUNT_MAX; i++ ) {
		if( !GruntLive( i ) || g_pool.state[i] == DOD_GRUNT_FREE )
			continue;
		CDodGrunt *e = g_ents[i];
		const int axis = g_pool.team[i] == DOD_TEAM_AXIS;
		if( g_pool.state[i] == DOD_GRUNT_DEAD ) {
			GruntPose( e, 3, axis );
			e->m_phase += dt * e->m_flFrameRate;
			if( e->m_phase > 255.0f )
				e->m_phase = 255.0f;
			e->pev->frame = e->m_phase;
			e->pev->framerate = 0.0f;
			e->pev->animtime = now;
			continue;
		}
		live++;
		GruntCover( i, now );
		DodGrunt_Move( &g_pool, i, now, dt );
		if( DodGrunt_TakeCuriousWalk( &g_pool, i ) && ( g_alert_logs < 24 || CVAR_GET_FLOAT( "dod_grunt_log" ) > 0.0f )) {
			/* the curious state: it heard a shot, its look found no one, and it goes to see */
			g_alert_logs++;
			const char *name = e->pev->targetname ? STRING( e->pev->targetname ) : NULL;
			ALERT( at_console, "GRUNT %d%s%s (%s) goes to look where the shot came from, %.0f %.0f\n", i,
				name && *name ? " $" : "", name ? name : "", g_pool.team[i] == DOD_TEAM_AXIS ? "axis" : "allies",
				g_pool.target_x[i], g_pool.target_y[i] );
		}
		if( DodGrunt_TakeOrderDone( &g_pool, i ) ) {
			if( g_pool.cover[i] == DOD_GRUNT_COVER_MOVING )
				g_pool.cover[i] = DOD_GRUNT_COVER_HELD;	/* its own move: the script did not ask */
			else
				DodGC_MohaaEntityEvent( e->edict(), "movedone" );	/* "$guy waittill movedone" */
		}
		if( DodGrunt_CheckDue( &g_pool, i, now ) )
			GruntCheck( i );
		if( DodGrunt_ShotDue( &g_pool, i, now, (int)CVAR_GET_FLOAT( "dod_grunt_skill" ) ) )
			GruntShoot( i );
		const int moving = ( g_pool.state[i] == DOD_GRUNT_WANDER || g_pool.state[i] == DOD_GRUNT_ADVANCE ) && !g_pool.blocked[i];
		const int pose = !moving ? 0 : ( g_pool.state[i] == DOD_GRUNT_ADVANCE ? 2 : 1 );
		GruntPose( e, pose, axis );
		UTIL_SetOrigin( e->pev, Vector( g_pool.x[i], g_pool.y[i], g_pool.z[i] ) );
		e->pev->angles = Vector( 0, g_pool.yaw[i], 0 );
		/* the pose's own cycle: the pool keeps the stride phase; a standing grunt breathes on the stand cycle */
		e->pev->frame = g_pool.phase[i];
		e->pev->framerate = 0.0f;
		e->pev->animtime = now;
	}
	const unsigned long long us = GruntClock() - t0;
	g_us_total += us;
	if( us > g_us_max )
		g_us_max = us;
	g_us_frames++;
	GruntLogCost( live );
}
