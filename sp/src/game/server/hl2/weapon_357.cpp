//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose:		357 - hand gun
//
// $NoKeywords: $
//=============================================================================//

#include "cbase.h"
#ifdef EZ2_VR
#include "vr_server_weapon.h"
#endif
#include "npcevent.h"
#include "basehlcombatweapon.h"
#include "basecombatcharacter.h"
#include "ai_basenpc.h"
#include "player.h"
#include "gamerules.h"
#include "in_buttons.h"
#include "soundent.h"
#include "game.h"
#include "vstdlib/random.h"
#include "engine/IEngineSound.h"
#include "te_effect_dispatch.h"
#include "gamestats.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

//-----------------------------------------------------------------------------
// CWeapon357
//-----------------------------------------------------------------------------

#ifdef MAPBASE
extern acttable_t *GetPistolActtable();
extern int GetPistolActtableCount();
#endif

class CWeapon357 : public CBaseHLCombatWeapon
{
	DECLARE_CLASS( CWeapon357, CBaseHLCombatWeapon );
public:

	CWeapon357( void );

	void	PrimaryAttack( void );
	void	Operator_HandleAnimEvent( animevent_t *pEvent, CBaseCombatCharacter *pOperator );
#ifdef EZ2_VR
	void Precache() override;
	void ItemPostFrame() override;
	bool Reload() override;
	bool HasAmmo() override;
	bool HasAnyAmmo() override;
	bool VRApplyMagazineAction( CBasePlayer &player, EZ2VR_MagazineAction action, const Vector &origin,
		const QAngle &rotation, int rounds ) override;
#endif

	float	WeaponAutoAimScale()	{ return 0.6f; }

#ifdef MAPBASE
	int		CapabilitiesGet( void ) { return bits_CAP_WEAPON_RANGE_ATTACK1; }

	virtual int	GetMinBurst() { return 1; }
	virtual int	GetMaxBurst() { return 1; }
	virtual float	GetMinRestTime( void ) { return 1.0f; }
	virtual float	GetMaxRestTime( void ) { return 2.5f; }

	virtual float GetFireRate( void )
	{
#ifdef EZ2
		if (m_hLeftHandGun != NULL)
			return 0.5f;
#endif

		return 1.0f;
	}

	virtual const Vector& GetBulletSpread( void )
	{
		static Vector cone = VECTOR_CONE_15DEGREES;
		if (!GetOwner() || !GetOwner()->IsNPC())
			return cone;

		static Vector AllyCone = VECTOR_CONE_2DEGREES;
		static Vector NPCCone = VECTOR_CONE_5DEGREES;

		if( GetOwner()->MyNPCPointer()->IsPlayerAlly() )
		{
			// 357 allies should be cooler
			return AllyCone;
		}

		return NPCCone;
	}

	void	FireNPCPrimaryAttack( CBaseCombatCharacter *pOperator, Vector &vecShootOrigin, Vector &vecShootDir );
	void	Operator_ForceNPCFire( CBaseCombatCharacter  *pOperator, bool bSecondary );

	virtual acttable_t		*GetBackupActivityList() { return GetPistolActtable(); }
	virtual int				GetBackupActivityListCount() { return GetPistolActtableCount(); }
#endif

	DECLARE_SERVERCLASS();
	DECLARE_DATADESC();
#ifdef MAPBASE
	DECLARE_ACTTABLE();
#endif

#ifdef EZ2
	WeaponClass_t			WeaponClassify() { return WEPCLASS_HANDGUN; }
	virtual void			SetActivity( Activity act, float duration );

	bool				CanDualWield() const { return true; }
#endif

#ifdef EZ2_VR
private:
	enum { VR_EMPTY, VR_LIVE, VR_SPENT };
	static constexpr int kVRChambers = 6;
	int m_iVRChambers[kVRChambers] = {};
	int m_iVRChamber = 0;
	bool m_bVRCylinderOpen = false;
	bool m_bVRPhysical = false;
	bool VRUpdateCylinder( CBasePlayer *player );
#endif
};

LINK_ENTITY_TO_CLASS( weapon_357, CWeapon357 );

PRECACHE_WEAPON_REGISTER( weapon_357 );

IMPLEMENT_SERVERCLASS_ST( CWeapon357, DT_Weapon357 )
END_SEND_TABLE()

BEGIN_DATADESC( CWeapon357 )

#ifdef EZ2
	DEFINE_FIELD( m_hLeftHandGun, FIELD_EHANDLE ),
#endif
#ifdef EZ2_VR
	DEFINE_ARRAY( m_iVRChambers, FIELD_INTEGER, classNameTypedef::kVRChambers ),
	DEFINE_FIELD( m_iVRChamber, FIELD_INTEGER ),
	DEFINE_FIELD( m_bVRCylinderOpen, FIELD_BOOLEAN ),
	DEFINE_FIELD( m_bVRPhysical, FIELD_BOOLEAN ),
#endif

END_DATADESC()

#ifdef MAPBASE
acttable_t	CWeapon357::m_acttable[] =
{
#if EXPANDED_HL2_WEAPON_ACTIVITIES
	{ ACT_IDLE,						ACT_IDLE_REVOLVER,					true },
	{ ACT_IDLE_ANGRY,				ACT_IDLE_ANGRY_REVOLVER,				true },
	{ ACT_RANGE_ATTACK1,			ACT_RANGE_ATTACK_REVOLVER,			true },
	{ ACT_RELOAD,					ACT_RELOAD_REVOLVER,					true },
	{ ACT_WALK_AIM,					ACT_WALK_AIM_REVOLVER,				true },
	{ ACT_RUN_AIM,					ACT_RUN_AIM_REVOLVER,				true },
	{ ACT_GESTURE_RANGE_ATTACK1,	ACT_GESTURE_RANGE_ATTACK_REVOLVER,	true },
	{ ACT_RELOAD_LOW,				ACT_RELOAD_REVOLVER_LOW,				false },
	{ ACT_RANGE_ATTACK1_LOW,		ACT_RANGE_ATTACK_REVOLVER_LOW,		false },
	{ ACT_COVER_LOW,				ACT_COVER_REVOLVER_LOW,				false },
	{ ACT_RANGE_AIM_LOW,			ACT_RANGE_AIM_REVOLVER_LOW,			false },
	{ ACT_GESTURE_RELOAD,			ACT_GESTURE_RELOAD_REVOLVER,			false },
	{ ACT_WALK,						ACT_WALK_REVOLVER,					true },
	{ ACT_RUN,						ACT_RUN_REVOLVER,					true },
#else
	{ ACT_IDLE,						ACT_IDLE_PISTOL,				true },
	{ ACT_IDLE_ANGRY,				ACT_IDLE_ANGRY_PISTOL,			true },
	{ ACT_RANGE_ATTACK1,			ACT_RANGE_ATTACK_PISTOL,		true },
	{ ACT_RELOAD,					ACT_RELOAD_PISTOL,				true },
	{ ACT_WALK_AIM,					ACT_WALK_AIM_PISTOL,			true },
	{ ACT_RUN_AIM,					ACT_RUN_AIM_PISTOL,				true },
	{ ACT_GESTURE_RANGE_ATTACK1,	ACT_GESTURE_RANGE_ATTACK_PISTOL,true },
	{ ACT_RELOAD_LOW,				ACT_RELOAD_PISTOL_LOW,			false },
	{ ACT_RANGE_ATTACK1_LOW,		ACT_RANGE_ATTACK_PISTOL_LOW,	false },
	{ ACT_COVER_LOW,				ACT_COVER_PISTOL_LOW,			false },
	{ ACT_RANGE_AIM_LOW,			ACT_RANGE_AIM_PISTOL_LOW,		false },
	{ ACT_GESTURE_RELOAD,			ACT_GESTURE_RELOAD_PISTOL,		false },
	{ ACT_WALK,						ACT_WALK_PISTOL,				false },
	{ ACT_RUN,						ACT_RUN_PISTOL,					false },
#endif

	// 
	// Activities ported from weapon_alyxgun below
	// 

	// Readiness activities (not aiming)
#if EXPANDED_HL2_WEAPON_ACTIVITIES
	{ ACT_IDLE_RELAXED,				ACT_IDLE_PISTOL_RELAXED,		false },//never aims
	{ ACT_IDLE_STIMULATED,			ACT_IDLE_PISTOL_STIMULATED,		false },
#else
	{ ACT_IDLE_RELAXED,				ACT_IDLE_PISTOL,				false },//never aims
	{ ACT_IDLE_STIMULATED,			ACT_IDLE_STIMULATED,			false },
#endif
	{ ACT_IDLE_AGITATED,			ACT_IDLE_ANGRY_PISTOL,			false },//always aims
	{ ACT_IDLE_STEALTH,				ACT_IDLE_STEALTH_PISTOL,		false },

#if EXPANDED_HL2_WEAPON_ACTIVITIES
	{ ACT_WALK_RELAXED,				ACT_WALK_PISTOL_RELAXED,		false },//never aims
	{ ACT_WALK_STIMULATED,			ACT_WALK_PISTOL_STIMULATED,		false },
#else
	{ ACT_WALK_RELAXED,				ACT_WALK,						false },//never aims
	{ ACT_WALK_STIMULATED,			ACT_WALK_STIMULATED,			false },
#endif
	{ ACT_WALK_AGITATED,			ACT_WALK_AIM_PISTOL,			false },//always aims
	{ ACT_WALK_STEALTH,				ACT_WALK_STEALTH_PISTOL,		false },
	
#if EXPANDED_HL2_WEAPON_ACTIVITIES
	{ ACT_RUN_RELAXED,				ACT_RUN_PISTOL_RELAXED,			false },//never aims
	{ ACT_RUN_STIMULATED,			ACT_RUN_PISTOL_STIMULATED,		false },
#else
	{ ACT_RUN_RELAXED,				ACT_RUN,						false },//never aims
	{ ACT_RUN_STIMULATED,			ACT_RUN_STIMULATED,				false },
#endif
	{ ACT_RUN_AGITATED,				ACT_RUN_AIM_PISTOL,				false },//always aims
	{ ACT_RUN_STEALTH,				ACT_RUN_STEALTH_PISTOL,			false },

	// Readiness activities (aiming)
	{ ACT_IDLE_AIM_RELAXED,			ACT_IDLE_PISTOL,				false },//never aims	
	{ ACT_IDLE_AIM_STIMULATED,		ACT_IDLE_ANGRY_PISTOL,			false },
	{ ACT_IDLE_AIM_AGITATED,		ACT_IDLE_ANGRY_PISTOL,			false },//always aims
	{ ACT_IDLE_AIM_STEALTH,			ACT_IDLE_STEALTH_PISTOL,		false },

	{ ACT_WALK_AIM_RELAXED,			ACT_WALK,						false },//never aims
	{ ACT_WALK_AIM_STIMULATED,		ACT_WALK_AIM_PISTOL,			false },
	{ ACT_WALK_AIM_AGITATED,		ACT_WALK_AIM_PISTOL,			false },//always aims
	{ ACT_WALK_AIM_STEALTH,			ACT_WALK_AIM_STEALTH_PISTOL,	false },//always aims

	{ ACT_RUN_AIM_RELAXED,			ACT_RUN,						false },//never aims
	{ ACT_RUN_AIM_STIMULATED,		ACT_RUN_AIM_PISTOL,				false },
	{ ACT_RUN_AIM_AGITATED,			ACT_RUN_AIM_PISTOL,				false },//always aims
	{ ACT_RUN_AIM_STEALTH,			ACT_RUN_AIM_STEALTH_PISTOL,		false },//always aims
	//End readiness activities

	// Crouch activities
	{ ACT_CROUCHIDLE_STIMULATED,	ACT_CROUCHIDLE_STIMULATED,		false },
	{ ACT_CROUCHIDLE_AIM_STIMULATED,ACT_RANGE_AIM_PISTOL_LOW,		false },//always aims
	{ ACT_CROUCHIDLE_AGITATED,		ACT_RANGE_AIM_PISTOL_LOW,		false },//always aims

	// Readiness translations
	{ ACT_READINESS_RELAXED_TO_STIMULATED, ACT_READINESS_PISTOL_RELAXED_TO_STIMULATED, false },
	{ ACT_READINESS_RELAXED_TO_STIMULATED_WALK, ACT_READINESS_PISTOL_RELAXED_TO_STIMULATED_WALK, false },
	{ ACT_READINESS_AGITATED_TO_STIMULATED, ACT_READINESS_PISTOL_AGITATED_TO_STIMULATED, false },
	{ ACT_READINESS_STIMULATED_TO_RELAXED, ACT_READINESS_PISTOL_STIMULATED_TO_RELAXED, false },

#if EXPANDED_HL2_COVER_ACTIVITIES
	{ ACT_RANGE_AIM_MED,			ACT_RANGE_AIM_REVOLVER_MED,			false },
	{ ACT_RANGE_ATTACK1_MED,		ACT_RANGE_ATTACK_REVOLVER_MED,		false },
#endif

#ifdef MAPBASE
	// HL2:DM activities (for third-person animations in SP)
#if EXPANDED_HL2DM_ACTIVITIES
	{ ACT_HL2MP_IDLE,					ACT_HL2MP_IDLE_REVOLVER,                    false },
	{ ACT_HL2MP_RUN,					ACT_HL2MP_RUN_REVOLVER,                    false },
	{ ACT_HL2MP_WALK,					ACT_HL2MP_WALK_REVOLVER,                    false },
	{ ACT_HL2MP_IDLE_CROUCH,			ACT_HL2MP_IDLE_CROUCH_REVOLVER,            false },
	{ ACT_HL2MP_WALK_CROUCH,			ACT_HL2MP_WALK_CROUCH_REVOLVER,            false },
	{ ACT_HL2MP_GESTURE_RANGE_ATTACK,	ACT_HL2MP_GESTURE_RANGE_ATTACK_REVOLVER,    false },
	{ ACT_HL2MP_GESTURE_RANGE_ATTACK2,	ACT_HL2MP_GESTURE_RANGE_ATTACK2_REVOLVER,    false },
	{ ACT_HL2MP_GESTURE_RELOAD,			ACT_HL2MP_GESTURE_RELOAD_REVOLVER,        false },
	{ ACT_HL2MP_JUMP,					ACT_HL2MP_JUMP_REVOLVER,                    false },
#else
	{ ACT_HL2MP_IDLE,					ACT_HL2MP_IDLE_PISTOL,                    false },
	{ ACT_HL2MP_RUN,					ACT_HL2MP_RUN_PISTOL,                    false },
	{ ACT_HL2MP_IDLE_CROUCH,			ACT_HL2MP_IDLE_CROUCH_PISTOL,            false },
	{ ACT_HL2MP_WALK_CROUCH,			ACT_HL2MP_WALK_CROUCH_PISTOL,            false },
	{ ACT_HL2MP_GESTURE_RANGE_ATTACK,	ACT_HL2MP_GESTURE_RANGE_ATTACK_PISTOL,    false },
	{ ACT_HL2MP_GESTURE_RELOAD,			ACT_HL2MP_GESTURE_RELOAD_PISTOL,        false },
	{ ACT_HL2MP_JUMP,					ACT_HL2MP_JUMP_PISTOL,                    false },
#endif
#endif
};


IMPLEMENT_ACTTABLE( CWeapon357 );

// Allows Weapon_BackupActivity() to access the 357's activity table.
acttable_t *Get357Acttable()
{
	return CWeapon357::m_acttable;
}

int Get357ActtableCount()
{
	return ARRAYSIZE(CWeapon357::m_acttable);
}
#endif

#ifdef EZ2
void CWeapon357::SetActivity( Activity act, float duration )
{
	// HACKHACK: Can't recompile all of the models to have this right now
	if (act == ACT_RANGE_ATTACK_DUAL_PISTOLS && SelectWeightedSequence( act ) == ACTIVITY_NOT_AVAILABLE)
		act = ACT_RANGE_ATTACK_REVOLVER;

	BaseClass::SetActivity( act, duration );
}
#endif

//-----------------------------------------------------------------------------
// Purpose: Constructor
//-----------------------------------------------------------------------------
CWeapon357::CWeapon357( void )
{
	m_bReloadsSingly	= false;
	m_bFiresUnderwater	= false;

#ifdef MAPBASE
	m_fMinRange1		= 24;
	m_fMaxRange1		= 1000;
	m_fMinRange2		= 24;
	m_fMaxRange2		= 200;
#endif
}

#ifdef EZ2_VR
void CWeapon357::Precache()
{
	BaseClass::Precache();
	EZ2VR_PrecacheReloadProps( GetClassname() );
}

bool CWeapon357::HasAmmo()
{
	return VRMagazineProfile( ToBasePlayer( GetOwner() ) ) || BaseClass::HasAmmo();
}

bool CWeapon357::HasAnyAmmo()
{
	return VRMagazineProfile( ToBasePlayer( GetOwner() ) ) || BaseClass::HasAnyAmmo();
}

bool CWeapon357::Reload()
{
	return !VRMagazineProfile( ToBasePlayer( GetOwner() ) ) && BaseClass::Reload();
}

bool CWeapon357::VRUpdateCylinder( CBasePlayer *player )
{
	const bool physical = VRMagazineProfile( player ) != nullptr;
	if ( !physical )
	{
		m_bVRPhysical = false;
		VRSetPhysState( false, false, false, -1.0f );
		return false;
	}

	int live = 0;
	int occupied = 0;
	for ( int chamber : m_iVRChambers )
	{
		live += chamber == VR_LIVE ? 1 : 0;
		occupied += chamber != VR_EMPTY ? 1 : 0;
	}
	if ( !m_bVRPhysical || live != m_iClip1 )
	{
		AbortReload();
		occupied = 0;
		for ( int i = 0; i < kVRChambers; ++i )
		{
			m_iVRChambers[i] = i < m_iClip1 ? VR_LIVE : VR_EMPTY;
			occupied += m_iVRChambers[i] != VR_EMPTY ? 1 : 0;
		}
		m_iVRChamber = 0;
		m_bVRCylinderOpen = false;
	}
	m_bVRPhysical = true;
	VRSetPhysState( true, occupied > 0, !m_bVRCylinderOpen && m_iClip1 > 0, m_bVRCylinderOpen ? 1.0f : 0.0f,
		false, EZ2VR_IsWeaponTwoHanded( this ), false );
	return true;
}

bool CWeapon357::VRApplyMagazineAction( CBasePlayer &player, EZ2VR_MagazineAction action,
	const Vector &origin, const QAngle &rotation, int rounds )
{
	const auto *profile = VRMagazineProfile( &player );
	if ( !profile || player.GetActiveWeapon() != this )
		return false;
	VRUpdateCylinder( &player );
	if ( action == EZ2VR_TOGGLE_CYLINDER )
	{
		m_bVRCylinderOpen = !m_bVRCylinderOpen;
		WeaponSound( RELOAD );
		VREmitEvent( EZ2VR_EVENT_CYLINDER_SNAP );
		VRUpdateCylinder( &player );
		return true;
	}
	if ( action == EZ2VR_CLOSE_CYLINDER )
	{
		if ( !m_bVRCylinderOpen )
			return false;
		m_bVRCylinderOpen = false;
		WeaponSound( RELOAD );
		VREmitEvent( EZ2VR_EVENT_CYLINDER_SNAP );
		VRUpdateCylinder( &player );
		return true;
	}
	if ( !m_bVRCylinderOpen )
		return false;

	if ( action == EZ2VR_DUMP_CYLINDER )
	{
		const bool allowDumpLive = ( rounds > 0 );
		int dumped = 0;
		// Pass 1: Effortlessly dump ALL spent brass casings first (never blocked if pressed near a wall).
		for ( int &chamber : m_iVRChambers )
		{
			if ( chamber != VR_SPENT )
				continue;
			EZ2VR_EjectReloadProp( *profile, GetPrimaryAmmoType(), EZ2VR_EJECTED_SPENT_HULL, origin, rotation );
			chamber = VR_EMPTY;
			++dumped;
		}
		// Pass 2: If no spent casings remained and the player tilted steeply / shook firmly, also dump live rounds.
		if ( dumped == 0 && allowDumpLive )
		{
			for ( int &chamber : m_iVRChambers )
			{
				if ( chamber != VR_LIVE )
					continue;
				if ( !EZ2VR_EjectReloadProp( *profile, GetPrimaryAmmoType(), EZ2VR_EJECTED_LIVE_ROUND, origin, rotation ) )
				{
					// Even if blocked by geometry, return the live round to reserve instead of getting stuck.
					player.GiveAmmo( 1, GetPrimaryAmmoType(), true );
				}
				if ( m_iClip1 > 0 )
					--m_iClip1;
				chamber = VR_EMPTY;
				++dumped;
			}
		}
		if ( dumped > 0 )
		{
			WeaponSound( SPECIAL1 );
			VREmitEvent( EZ2VR_EVENT_MAG_EJECT );
			VRUpdateCylinder( &player );
		}
		return dumped > 0;
	}

	if ( ( action != EZ2VR_CHECK_INSERT && action != EZ2VR_INSERT_MAG ) || rounds <= 0 )
		return false;
	int empty = 0;
	for ( int chamber : m_iVRChambers )
		empty += chamber == VR_EMPTY ? 1 : 0;
	if ( empty <= 0 )
		return false;
	if ( action == EZ2VR_INSERT_MAG )
	{
		const int toLoad = MIN( rounds, empty );
		const int surplus = rounds - toLoad;
		m_iClip1 += toLoad;
		if ( surplus > 0 )
			player.GiveAmmo( surplus, GetPrimaryAmmoType(), true );
		int remaining = toLoad;
		for ( int i = 0; i < kVRChambers && remaining > 0; ++i )
		{
			int &chamber = m_iVRChambers[( m_iVRChamber + i ) % kVRChambers];
			if ( chamber == VR_EMPTY )
			{
				chamber = VR_LIVE;
				--remaining;
			}
		}
		WeaponSound( RELOAD );
		VREmitEvent( EZ2VR_EVENT_MAG_INSERT );
		VRUpdateCylinder( &player );
	}
	return true;
}

void CWeapon357::ItemPostFrame()
{
	CBasePlayer *player = ToBasePlayer( GetOwner() );
	if ( !VRUpdateCylinder( player ) )
	{
		BaseClass::ItemPostFrame();
		return;
	}
	if ( ( player->m_afButtonPressed & IN_ATTACK ) && m_flNextPrimaryAttack <= gpGlobals->curtime &&
		( player->GetWaterLevel() < 3 || m_bFiresUnderwater ) )
		PrimaryAttack();
	else
		WeaponIdle();
}
#endif

//-----------------------------------------------------------------------------
// Purpose:
//-----------------------------------------------------------------------------
void CWeapon357::Operator_HandleAnimEvent( animevent_t *pEvent, CBaseCombatCharacter *pOperator )
{
	CBasePlayer *pOwner = ToBasePlayer( GetOwner() );

	switch( pEvent->event )
	{
		case EVENT_WEAPON_RELOAD:
			{
#ifdef EZ2_VR
				if ( VRMagazineProfile( pOwner ) )
					break;
#endif
				CEffectData data;

				// Emit six spent shells
				for ( int i = 0; i < 6; i++ )
				{
					data.m_vOrigin = pOwner->WorldSpaceCenter() + RandomVector( -4, 4 );
					data.m_vAngles = QAngle( 90, random->RandomInt( 0, 360 ), 0 );
					data.m_nEntIndex = entindex();

					DispatchEffect( "ShellEject", data );
				}

				break;
			}
#ifdef MAPBASE
		case EVENT_WEAPON_PISTOL_FIRE:
			{
#ifdef EZ2
				// HACKHACK: Ignore the regular firing event while dual-wielding
				if (GetLeftHandGun())
					return;
#endif

				Vector vecShootOrigin, vecShootDir;
				vecShootOrigin = pOperator->Weapon_ShootPosition();

				CAI_BaseNPC *npc = pOperator->MyNPCPointer();
				ASSERT( npc != NULL );

				vecShootDir = npc->GetActualShootTrajectory( vecShootOrigin );

				FireNPCPrimaryAttack( pOperator, vecShootOrigin, vecShootDir );
			}
			break;
		default:
			BaseClass::Operator_HandleAnimEvent( pEvent, pOperator );
			break;
#endif
	}
}

#ifdef MAPBASE
//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
void CWeapon357::FireNPCPrimaryAttack( CBaseCombatCharacter *pOperator, Vector &vecShootOrigin, Vector &vecShootDir )
{
	CSoundEnt::InsertSound( SOUND_COMBAT|SOUND_CONTEXT_GUNFIRE, pOperator->GetAbsOrigin(), SOUNDENT_VOLUME_PISTOL, 0.2, pOperator, SOUNDENT_CHANNEL_WEAPON, pOperator->GetEnemy() );

	WeaponSound( SINGLE_NPC );
	pOperator->FireBullets( 1, vecShootOrigin, vecShootDir, VECTOR_CONE_PRECALCULATED, MAX_TRACE_LENGTH, m_iPrimaryAmmoType, 1 );
	pOperator->DoMuzzleFlash();
	m_iClip1 = m_iClip1 - 1;
}

//-----------------------------------------------------------------------------
// Purpose: Some things need this. (e.g. the new Force(X)Fire inputs or blindfire actbusy)
//-----------------------------------------------------------------------------
void CWeapon357::Operator_ForceNPCFire( CBaseCombatCharacter *pOperator, bool bSecondary )
{
	// Ensure we have enough rounds in the clip
	m_iClip1++;

	Vector vecShootOrigin, vecShootDir;
	QAngle	angShootDir;
	GetAttachment( LookupAttachment( "muzzle" ), vecShootOrigin, angShootDir );
	AngleVectors( angShootDir, &vecShootDir );
	FireNPCPrimaryAttack( pOperator, vecShootOrigin, vecShootDir );
}
#endif

#ifdef EZ2
// Hack for 357 achievement (see achievements_EZ2.cpp)
extern bool g_bEZ2357AchievementHack;
#endif

//-----------------------------------------------------------------------------
// Purpose:
//-----------------------------------------------------------------------------
void CWeapon357::PrimaryAttack( void )
{
	// Only the player fires this way so we can cast
	CBasePlayer *pPlayer = ToBasePlayer( GetOwner() );

	if ( !pPlayer )
	{
		return;
	}

#ifdef EZ2_VR
	const bool physical = VRUpdateCylinder( pPlayer );
	Vector vecSrc, vecAiming;
	const EZ2VR_AimResult aim = EZ2VR_SetupWeaponAim( this, pPlayer, vecSrc, vecAiming, AUTOAIM_SCALE_DEFAULT );
	if ( aim == EZ2VR_AIM_BLOCKED || ( physical && aim != EZ2VR_AIM_TRACKED ) )
		return;
	if ( physical )
	{
		if ( m_bVRCylinderOpen )
			return;
		int &chamber = m_iVRChambers[m_iVRChamber];
		m_iVRChamber = ( m_iVRChamber + 1 ) % kVRChambers;
		if ( chamber != VR_LIVE )
		{
			WeaponSound( EMPTY );
			m_flNextPrimaryAttack = gpGlobals->curtime + 0.2f;
			return;
		}
		chamber = VR_SPENT;
	}
	else
#endif
	if ( m_iClip1 <= 0 )
	{
		if ( !m_bFireOnEmpty )
		{
			Reload();
		}
		else
		{
			WeaponSound( EMPTY );
			m_flNextPrimaryAttack = 0.15;
		}

		return;
	}

	m_iPrimaryAttacks++;
	gamestats->Event_WeaponFired( pPlayer, true, GetClassname() );

	WeaponSound( SINGLE );
	pPlayer->DoMuzzleFlash();

	SendWeaponAnim( ACT_VM_PRIMARYATTACK );
	pPlayer->SetAnimation( PLAYER_ATTACK1 );

	m_flNextPrimaryAttack = gpGlobals->curtime + 0.75;
	m_flNextSecondaryAttack = gpGlobals->curtime + 0.75;

	m_iClip1--;
#ifdef EZ2_VR
	if ( physical )
		VRBumpShotSerial();
#endif

#ifndef EZ2_VR
	Vector vecSrc = pPlayer->Weapon_ShootPosition();
	Vector vecAiming = pPlayer->GetAutoaimVector( AUTOAIM_SCALE_DEFAULT );
#endif

#ifdef EZ2
	// Hack for 357 achievement
	g_bEZ2357AchievementHack = true;
#endif

	pPlayer->FireBullets( 1, vecSrc, vecAiming, vec3_origin, MAX_TRACE_LENGTH, m_iPrimaryAmmoType, 0 );

#ifdef EZ2
	// Hack for 357 achievement
	g_bEZ2357AchievementHack = false;
#endif

	pPlayer->SetMuzzleFlashTime( gpGlobals->curtime + 0.5 );

	//Disorient the player
#ifdef EZ2_VR
	if ( aim != EZ2VR_AIM_TRACKED )
	{
#endif
	QAngle angles = pPlayer->GetLocalAngles();

	angles.x += random->RandomInt( -1, 1 );
	angles.y += random->RandomInt( -1, 1 );
	angles.z = 0;

	pPlayer->SnapEyeAngles( angles );

	pPlayer->ViewPunch( QAngle( -8, random->RandomFloat( -2, 2 ), 0 ) );
#ifdef EZ2_VR
	}
#endif

	CSoundEnt::InsertSound( SOUND_COMBAT, GetAbsOrigin(), 600, 0.2, GetOwner() );

	if ( !m_iClip1 && pPlayer->GetAmmoCount( m_iPrimaryAmmoType ) <= 0 )
	{
		// HEV suit - indicate out of ammo condition
		pPlayer->SetSuitUpdate( "!HEV_AMO0", FALSE, 0 ); 
	}
}
