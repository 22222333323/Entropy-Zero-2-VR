//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#include "cbase.h"
#ifdef EZ2_VR
#include "gamerules.h"
#include "vr_server_weapon.h"
#endif
#include "basehlcombatweapon.h"
#include "soundent.h"
#include "ai_basenpc.h"
#include "game.h"
#include "in_buttons.h"
#include "gamestats.h"
#ifdef CSS_WEAPONS_IN_HL2
#include "ammodef.h"
#endif

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

IMPLEMENT_SERVERCLASS_ST( CHLMachineGun, DT_HLMachineGun )
END_SEND_TABLE()

//=========================================================
//	>> CHLSelectFireMachineGun
//=========================================================
BEGIN_DATADESC( CHLMachineGun )

	DEFINE_FIELD( m_nShotsFired,	FIELD_INTEGER ),
	DEFINE_FIELD( m_flNextSoundTime, FIELD_TIME ),
#ifdef EZ2_VR
	DEFINE_FIELD( m_bVRWasPhysical, FIELD_BOOLEAN ),
	DEFINE_FIELD( m_bVRMagazineInserted, FIELD_BOOLEAN ),
	DEFINE_FIELD( m_bVRChambered, FIELD_BOOLEAN ),
	DEFINE_FIELD( m_bVRSlideLocked, FIELD_BOOLEAN ),
	DEFINE_FIELD( m_flVRInsertTime, FIELD_TIME ),
	DEFINE_FIELD( m_flVRAutoCycleEnd, FIELD_TIME ),
#endif

END_DATADESC()

#ifdef EZ2_VR
extern ConVar vr_ar2_proto_require_twohand;

void CBaseCombatWeapon::VRSetPhysState( bool active, bool magPresent, bool chambered, float rackTravel,
	bool slideLocked, bool twoHanded, bool needsTwoHand )
{
	SetVRMagazineInserted( magPresent );
	SetVRChambered( chambered );
	SetVRSlideLockedBack( slideLocked );
	SetVRTwoHanded( twoHanded );
	if ( rackTravel >= 0.0f )
		SetVRSlideProgress( rackTravel );
	else if ( slideLocked )
		SetVRSlideProgress( 1.0f );
	else
		SetVRSlideProgress( 0.0f );

	const float effectiveTravel = rackTravel >= 0.0f ? rackTravel : ( slideLocked ? 1.0f : -1.0f );
	const int travel = effectiveTravel < 0.0f ? 0 : 1 + static_cast<int>( clamp( effectiveTravel, 0.0f, 1.0f ) * 254.0f + 0.5f );
	int state = m_iVRPhysState & ( EZ2VR_PHYS_SHOT_MASK | EZ2VR_PHYS_EVENT_KIND_MASK | EZ2VR_PHYS_EVENT_SER_MASK );
	if ( active )
	{
		state |= EZ2VR_PHYS_ACTIVE | ( travel & EZ2VR_PHYS_TRAVEL_MASK );
		if ( magPresent )
			state |= EZ2VR_PHYS_MAG_PRESENT;
		if ( chambered )
			state |= EZ2VR_PHYS_CHAMBERED;
		if ( slideLocked )
			state |= EZ2VR_PHYS_SLIDE_LOCKED;
		if ( twoHanded )
			state |= EZ2VR_PHYS_TWO_HANDED;
		if ( needsTwoHand )
			state |= EZ2VR_PHYS_NEEDS_2H;
	}
	if ( m_iVRPhysState != state )
		m_iVRPhysState = state;
}

void CBaseCombatWeapon::VRBumpShotSerial()
{
	const int serial = ( ( ( m_iVRPhysState & EZ2VR_PHYS_SHOT_MASK ) >> EZ2VR_PHYS_SHOT_SHIFT ) + 1 ) & 0x1F;
	m_iVRPhysState = ( m_iVRPhysState & ~EZ2VR_PHYS_SHOT_MASK ) | ( serial << EZ2VR_PHYS_SHOT_SHIFT );
}

void CBaseCombatWeapon::VREmitEvent( EZ2VR_WeaponEvent_t eventKind )
{
	const int serial = ( ( ( m_iVRPhysState & EZ2VR_PHYS_EVENT_SER_MASK ) >> EZ2VR_PHYS_EVENT_SER_SHIFT ) + 1 ) & 0x0F;
	int state = m_iVRPhysState & ~( EZ2VR_PHYS_EVENT_KIND_MASK | EZ2VR_PHYS_EVENT_SER_MASK );
	state |= ( ( static_cast<int>( eventKind ) & 0x07 ) << EZ2VR_PHYS_EVENT_KIND_SHIFT );
	state |= ( serial << EZ2VR_PHYS_EVENT_SER_SHIFT );
	m_iVRPhysState = state;
}

const EZ2VR_MagazineProfile *CBaseHLCombatWeapon::VRMagazineProfile( CBasePlayer *player )
{
	if ( !player || player != GetOwner() || !EZ2VR_HasLocalVRSession() || g_pGameRules->IsMultiplayer() ||
		player != UTIL_GetLocalPlayer() || IsDualWielding() )
		return nullptr;
	return EZ2VR_FindMagazineProfile( GetClassname() );
}

const EZ2VR_MagazineProfile *EZ2VR_PhysicalMagazineProfile( CBaseCombatWeapon *weapon, CBasePlayer *player )
{
	auto *gun = dynamic_cast<CBaseHLCombatWeapon *>( weapon );
	return gun ? gun->VRMagazineProfile( player ) : nullptr;
}

bool EZ2VR_ApplyMagazineAction( CBaseCombatWeapon *weapon, CBasePlayer &player, EZ2VR_MagazineAction action,
	const Vector &origin, const QAngle &rotation, int rounds )
{
	auto *gun = dynamic_cast<CBaseHLCombatWeapon *>( weapon );
	return gun && gun->VRApplyMagazineAction( player, action, origin, rotation, rounds );
}

bool CHLMachineGun::VRUpdateMagazineState( CBasePlayer *player )
{
	const auto *profile = VRMagazineProfile( player );
	const auto *cfg = GetVRConfig();
	const bool physical = profile && profile->model;
	const bool changed = physical != m_bVRWasPhysical;
	if ( physical && changed )
	{
		AbortReload();
		m_bFireOnEmpty = false;
		m_bVRMagazineInserted = true;
		m_bVRChambered = m_iClip1 > 0;
		m_bVRSlideLocked = cfg && cfg->bSlideLocksOnEmpty && m_iClip1 <= 0;
		m_flVRInsertTime = 0.0f;
		m_flVRAutoCycleEnd = 0.0f;
	}
	m_bVRWasPhysical = physical;
	if ( m_iClip1 <= 0 )
		m_bVRChambered = false;
	if ( physical && !m_bVRMagazineInserted && m_iClip1 > ( m_bVRChambered ? 1 : 0 ) )
		m_bVRMagazineInserted = true;
	if ( profile && !profile->requiresRack )
	{
		m_bVRChambered = m_bVRMagazineInserted && m_iClip1 > 0;
		m_bVRSlideLocked = false;
	}
	const bool twoHanded = physical && EZ2VR_IsWeaponTwoHanded( this );
	const bool needsTwoHand = physical && cfg && cfg->bRequiresTwoHand && vr_ar2_proto_require_twohand.GetBool() && !twoHanded;
	if ( physical || changed )
	{
		float travel = physical ? EZ2VR_GetWeaponRackTravel( this ) : -1.0f;
		if ( travel < 0.0f && m_flVRAutoCycleEnd > gpGlobals->curtime )
		{
			// Smooth triangle wave 0 -> 1 -> 0 over 0.35s for AR2 receiver auto-cycle on cell insert.
			const float u = clamp( ( m_flVRAutoCycleEnd - gpGlobals->curtime ) / 0.35f, 0.0f, 1.0f );
			travel = 1.0f - fabsf( 2.0f * u - 1.0f );
		}
		VRSetPhysState( physical, m_bVRMagazineInserted, m_bVRChambered, travel,
			m_bVRSlideLocked, twoHanded, needsTwoHand );
		VRUpdateMagazineDisplay();
	}
	return physical;
}

bool CHLMachineGun::VRApplyMagazineAction( CBasePlayer &player, EZ2VR_MagazineAction action,
	const Vector &origin, const QAngle &rotation, int rounds )
{
	const auto *profile = VRMagazineProfile( &player );
	const auto *cfg = GetVRConfig();
	if ( !profile || !profile->model || player.GetActiveWeapon() != this || m_iClip1 < 0 )
		return false;
	VRUpdateMagazineState( &player );

	// Clip1 counts all live rounds in the weapon, including the chamber.
	switch ( action )
	{
	case EZ2VR_EJECT_MAG:
	{
		const int inChamber = profile->requiresRack && m_bVRChambered ? 1 : 0;
		if ( !m_bVRMagazineInserted ||
			!EZ2VR_EjectReloadProp( *profile, GetPrimaryAmmoType(), m_iClip1 - inChamber, origin, rotation ) )
			return false;
		m_iClip1 = inChamber;
		m_bVRChambered = inChamber > 0;
		m_bVRMagazineInserted = false;
		m_flVRInsertTime = gpGlobals->curtime + 0.35f;
		WeaponSound( SPECIAL1 );
		VREmitEvent( EZ2VR_EVENT_MAG_EJECT );
		break;
	}
	case EZ2VR_CHECK_INSERT:
	case EZ2VR_INSERT_MAG:
		if ( m_bVRMagazineInserted || rounds < 0 || rounds > GetMaxClip1() || gpGlobals->curtime < m_flVRInsertTime )
			return false;
		if ( action == EZ2VR_CHECK_INSERT )
			return true;
		m_iClip1 += rounds;
		m_bVRMagazineInserted = true;
		if ( !profile->requiresRack )
		{
			m_bVRChambered = m_iClip1 > 0;
			m_bVRSlideLocked = false;
			if ( cfg && cfg->bAutoCyclesReceiver )
				m_flVRAutoCycleEnd = gpGlobals->curtime + 0.35f;
		}
		WeaponSound( RELOAD );
		VREmitEvent( EZ2VR_EVENT_MAG_INSERT );
		break;
	case EZ2VR_RACK_BACK:
		if ( !profile->requiresRack )
			return false;
		if ( m_bVRChambered )
		{
			if ( profile->liveModel )
			{
				if ( !EZ2VR_EjectReloadProp( *profile, GetPrimaryAmmoType(), EZ2VR_EJECTED_LIVE_ROUND, origin, rotation ) )
					return false;
			}
			--m_iClip1;
			m_bVRChambered = false;
		}
		if ( cfg && cfg->bSupportsHKSlap && ( !m_bVRMagazineInserted || m_iClip1 <= 0 ) )
			m_bVRSlideLocked = true;
		break;
	case EZ2VR_RACK_FORWARD:
		if ( !profile->requiresRack )
			return false;
		if ( cfg && cfg->bSupportsHKSlap && m_bVRSlideLocked && ( !m_bVRMagazineInserted || m_iClip1 <= 0 ) )
		{
			// Keep MP5K cocking handle locked open in notch until slapped or released with a mag.
			break;
		}
		m_bVRSlideLocked = false;
		m_bVRChambered = m_bVRMagazineInserted && m_iClip1 > 0;
		if ( m_bVRChambered )
		{
			WeaponSound( SPECIAL2 );
			VREmitEvent( EZ2VR_EVENT_RACK_CHAMBER );
		}
		break;
	case EZ2VR_BOLT_RELEASE:
		if ( !cfg || !cfg->bSupportsBoltRelease || !m_bVRSlideLocked )
			return false;
		m_bVRSlideLocked = false;
		m_bVRChambered = m_bVRMagazineInserted && m_iClip1 > 0;
		WeaponSound( SPECIAL2 );
		VREmitEvent( EZ2VR_EVENT_RACK_CHAMBER );
		break;
	case EZ2VR_HK_SLAP:
		if ( !cfg || !cfg->bSupportsHKSlap || !m_bVRSlideLocked )
			return false;
		m_bVRSlideLocked = false;
		m_bVRChambered = m_bVRMagazineInserted && m_iClip1 > 0;
		WeaponSound( RELOAD );
		VREmitEvent( EZ2VR_EVENT_HK_SLAP );
		break;
	default:
		return false;
	}
	VRUpdateMagazineState( &player );
	return true;
}

void CHLMachineGun::VRFinishShot()
{
	const auto *cfg = GetVRConfig();
	m_bVRChambered = m_bVRMagazineInserted && m_iClip1 > 0;
	if ( m_iClip1 <= 0 && cfg && cfg->bSlideLocksOnEmpty )
		m_bVRSlideLocked = true;
	VRBumpShotSerial();
	const bool twoHanded = m_bVRWasPhysical && EZ2VR_IsWeaponTwoHanded( this );
	const bool needsTwoHand = m_bVRWasPhysical && cfg && cfg->bRequiresTwoHand && vr_ar2_proto_require_twohand.GetBool() && !twoHanded;
	VRSetPhysState( m_bVRWasPhysical, m_bVRMagazineInserted, m_bVRChambered,
		m_bVRWasPhysical ? EZ2VR_GetWeaponRackTravel( this ) : -1.0f,
		m_bVRSlideLocked, twoHanded, needsTwoHand );
	VRUpdateMagazineDisplay();
}

void CHLMachineGun::VRDryFire()
{
	if ( m_flNextPrimaryAttack <= gpGlobals->curtime )
	{
		WeaponSound( EMPTY );
		m_flNextPrimaryAttack = gpGlobals->curtime + 0.2f;
	}
}

bool CHLMachineGun::HasAmmo()
{
	return VRMagazineProfile( ToBasePlayer( GetOwner() ) ) || BaseClass::HasAmmo();
}

bool CHLMachineGun::HasAnyAmmo()
{
	return VRMagazineProfile( ToBasePlayer( GetOwner() ) ) || BaseClass::HasAnyAmmo();
}

bool CHLMachineGun::ReloadOrSwitchWeapons()
{
	return !VRMagazineProfile( ToBasePlayer( GetOwner() ) ) && BaseClass::ReloadOrSwitchWeapons();
}

void CHLMachineGun::HandleFireOnEmpty()
{
	CBasePlayer *player = ToBasePlayer( GetOwner() );
	if ( !VRMagazineProfile( player ) )
	{
		BaseClass::HandleFireOnEmpty();
		return;
	}
	Vector origin, forward;
	if ( EZ2VR_ResolveWeaponAim( this, player, origin, forward ) == EZ2VR_AIM_TRACKED )
		VRDryFire();
}
#endif


//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
CHLMachineGun::CHLMachineGun( void )
{
}

const Vector &CHLMachineGun::GetBulletSpread( void )
{
	static Vector cone = VECTOR_CONE_3DEGREES;
	return cone;
}

//-----------------------------------------------------------------------------
// Purpose: 
//
//
//-----------------------------------------------------------------------------
void CHLMachineGun::PrimaryAttack( void )
{
	// Only the player fires this way so we can cast
	CBasePlayer *pPlayer = ToBasePlayer( GetOwner() );
	if (!pPlayer)
		return;
	
	// Abort here to handle burst and auto fire modes
	if ( (UsesClipsForAmmo1() && m_iClip1 == 0) || ( !UsesClipsForAmmo1() && !pPlayer->GetAmmoCount(m_iPrimaryAmmoType) ) )
		return;

#ifdef EZ2_VR
	Vector vrMuzzle, vrForward;
	const EZ2VR_AimResult aim = EZ2VR_SetupWeaponAim( this, pPlayer, vrMuzzle, vrForward, AUTOAIM_SCALE_DEFAULT );
	const bool physical = VRUpdateMagazineState( pPlayer );
	if ( aim == EZ2VR_AIM_BLOCKED || ( physical && aim != EZ2VR_AIM_TRACKED ) )
		return;
	if ( physical && !m_bVRChambered )
	{
		VRDryFire();
		return;
	}
#endif

	m_nShotsFired++;

	pPlayer->DoMuzzleFlash();

	// To make the firing framerate independent, we may have to fire more than one bullet here on low-framerate systems, 
	// especially if the weapon we're firing has a really fast rate of fire.
	int iBulletsToFire = 0;
	float fireRate = GetFireRate();

	// MUST call sound before removing a round from the clip of a CHLMachineGun
	while ( m_flNextPrimaryAttack <= gpGlobals->curtime )
	{
		WeaponSound(SINGLE, m_flNextPrimaryAttack);
		m_flNextPrimaryAttack = m_flNextPrimaryAttack + fireRate;
		iBulletsToFire++;
	}

	// Make sure we don't fire more than the amount in the clip, if this weapon uses clips
	if ( UsesClipsForAmmo1() )
	{
		if ( iBulletsToFire > m_iClip1 )
			iBulletsToFire = m_iClip1;
		m_iClip1 -= iBulletsToFire;
	}
#ifdef EZ2_VR
	if ( physical && iBulletsToFire > 0 )
		VRFinishShot();
#endif

	m_iPrimaryAttacks++;
	gamestats->Event_WeaponFired( pPlayer, true, GetClassname() );

	// Fire the bullets
	FireBulletsInfo_t info;
	info.m_iShots = iBulletsToFire;
#ifdef EZ2_VR
	info.m_vecSrc = vrMuzzle;
	info.m_vecDirShooting = vrForward;
	if ( aim == EZ2VR_AIM_TRACKED )
		info.m_nFlags |= FIRE_BULLETS_TRACER_FROM_SOURCE;
#else
	info.m_vecSrc = pPlayer->Weapon_ShootPosition( );
	info.m_vecDirShooting = pPlayer->GetAutoaimVector( AUTOAIM_SCALE_DEFAULT );
#endif
	info.m_vecSpread = pPlayer->GetAttackSpread( this );
#ifdef EZ2_VR
	if ( aim == EZ2VR_AIM_TRACKED )
		info.m_vecSpread *= GetVRRecoilMultiplier();
#endif
	info.m_flDistance = MAX_TRACE_LENGTH;
	info.m_iAmmoType = m_iPrimaryAmmoType;
#ifdef EZ
	info.m_iTracerFreq = 1;
#else
	info.m_iTracerFreq = 2;
#endif

#ifdef CSS_WEAPONS_IN_HL2
	if (GetDamageMultiplier() != 1.0f)
	{
		info.m_flDamage = round( GetAmmoDef()->PlrDamage( info.m_iAmmoType ) * GetDamageMultiplier() );
		info.m_nFlags |= FIRE_BULLETS_NO_AUTO_GIB_TYPE;
	}
#endif
	FireBullets( info );

	//Factor in the view kick
	AddViewKick();

#ifdef CSS_WEAPONS_IN_HL2
	CSoundEnt::InsertSound( SOUND_COMBAT, GetAbsOrigin(), IsSilenced() ? SOUNDENT_VOLUME_MACHINEGUN / 3.0 : SOUNDENT_VOLUME_MACHINEGUN, 0.2, pPlayer );
#else
	CSoundEnt::InsertSound( SOUND_COMBAT, GetAbsOrigin(), SOUNDENT_VOLUME_MACHINEGUN, 0.2, pPlayer );
#endif
	
	if (!m_iClip1 && pPlayer->GetAmmoCount(m_iPrimaryAmmoType) <= 0)
	{
		// HEV suit - indicate out of ammo condition
		pPlayer->SetSuitUpdate("!HEV_AMO0", FALSE, 0); 
	}

	SendWeaponAnim( GetPrimaryAttackActivity() );
	pPlayer->SetAnimation( PLAYER_ATTACK1 );

	// Register a muzzleflash for the AI
	pPlayer->SetMuzzleFlashTime( gpGlobals->curtime + 0.5 );
}

//-----------------------------------------------------------------------------
// Purpose: 
// Input  : &info - 
//-----------------------------------------------------------------------------
void CHLMachineGun::FireBullets( const FireBulletsInfo_t &info )
{
	if(CBasePlayer *pPlayer = ToBasePlayer ( GetOwner() ) )
	{
		pPlayer->FireBullets(info);
	}
}

//-----------------------------------------------------------------------------
// Purpose: Weapon firing conditions
//-----------------------------------------------------------------------------
int CHLMachineGun::WeaponRangeAttack1Condition( float flDot, float flDist )
{
	if ( m_iClip1 <=0 )
	{
		return COND_NO_PRIMARY_AMMO;
	}
	else if ( flDist < m_fMinRange1 ) 
	{
		return COND_TOO_CLOSE_TO_ATTACK;
	}
	else if ( flDist > m_fMaxRange1 )
	{
		return COND_TOO_FAR_TO_ATTACK;
	}
	else if ( flDot < 0.5f )	// UNDONE: Why check this here? Isn't the AI checking this already?
	{
		return COND_NOT_FACING_ATTACK;
	}

	return COND_CAN_RANGE_ATTACK1;
}

//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
void CHLMachineGun::DoMachineGunKick( CBasePlayer *pPlayer, float dampEasy, float maxVerticleKickAngle, float fireDurationTime, float slideLimitTime )
{
	#define	KICK_MIN_X			0.2f	//Degrees
	#define	KICK_MIN_Y			0.2f	//Degrees
	#define	KICK_MIN_Z			0.1f	//Degrees

	QAngle vecScratch;
	
	//Find how far into our accuracy degradation we are
	float duration	= ( fireDurationTime > slideLimitTime ) ? slideLimitTime : fireDurationTime;
	float kickPerc = duration / slideLimitTime;

	// do this to get a hard discontinuity, clear out anything under 10 degrees punch
	pPlayer->ViewPunchReset( 10 );

	//Apply this to the view angles as well
	vecScratch.x = -( KICK_MIN_X + ( maxVerticleKickAngle * kickPerc ) );
	vecScratch.y = -( KICK_MIN_Y + ( maxVerticleKickAngle * kickPerc ) ) / 3;
	vecScratch.z = KICK_MIN_Z + ( maxVerticleKickAngle * kickPerc ) / 8;

	//Wibble left and right
	if ( random->RandomInt( -1, 1 ) >= 0 )
		vecScratch.y *= -1;

	//Wobble up and down
	if ( random->RandomInt( -1, 1 ) >= 0 )
		vecScratch.z *= -1;

	//If we're in easy, dampen the effect a bit
	if ( g_pGameRules->IsSkillLevel( SKILL_EASY ) )
	{
		for ( int i = 0; i < 3; i++ )
		{
			vecScratch[i] *= dampEasy;
		}
	}

	//Clip this to our desired min/max
	UTIL_ClipPunchAngleOffset( vecScratch, pPlayer->m_Local.m_vecPunchAngle, QAngle( 24.0f, 3.0f, 1.0f ) );

	//Add it to the view punch
	// NOTE: 0.5 is just tuned to match the old effect before the punch became simulated
#ifdef EZ2_VR
	float recoilScale = 1.0f;
	if ( CBaseCombatWeapon *pActive = pPlayer->GetActiveWeapon() )
		recoilScale = pActive->GetVRRecoilMultiplier();
	pPlayer->ViewPunch( vecScratch * ( 0.5f * recoilScale ) );
#else
	pPlayer->ViewPunch( vecScratch * 0.5 );
#endif
}

//-----------------------------------------------------------------------------
// Purpose: Reset our shots fired
//-----------------------------------------------------------------------------
bool CHLMachineGun::Deploy( void )
{
	m_nShotsFired = 0;

	return BaseClass::Deploy();
}



//-----------------------------------------------------------------------------
// Purpose: Make enough sound events to fill the estimated think interval
// returns: number of shots needed
//-----------------------------------------------------------------------------
int CHLMachineGun::WeaponSoundRealtime( WeaponSound_t shoot_type )
{
	int numBullets = 0;

	// ran out of time, clamp to current
	if (m_flNextSoundTime < gpGlobals->curtime)
	{
		m_flNextSoundTime = gpGlobals->curtime;
	}

	// make enough sound events to fill up the next estimated think interval
	float dt = clamp( m_flAnimTime - m_flPrevAnimTime, 0, 0.2 );
	if (m_flNextSoundTime < gpGlobals->curtime + dt)
	{
		WeaponSound( SINGLE_NPC, m_flNextSoundTime );
		m_flNextSoundTime += GetFireRate();
		numBullets++;
	}
	if (m_flNextSoundTime < gpGlobals->curtime + dt)
	{
		WeaponSound( SINGLE_NPC, m_flNextSoundTime );
		m_flNextSoundTime += GetFireRate();
		numBullets++;
	}

	return numBullets;
}




//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
void CHLMachineGun::ItemPostFrame( void )
{
	CBasePlayer *pOwner = ToBasePlayer( GetOwner() );
	
	if ( pOwner == NULL )
		return;
#ifdef EZ2_VR
	VRUpdateMagazineState( pOwner );
#endif

	// Debounce the recoiling counter
	if ( ( pOwner->m_nButtons & IN_ATTACK ) == false )
	{
		m_nShotsFired = 0;
	}

	BaseClass::ItemPostFrame();
}

IMPLEMENT_SERVERCLASS_ST( CHLSelectFireMachineGun, DT_HLSelectFireMachineGun )
END_SEND_TABLE()

//=========================================================
//	>> CHLSelectFireMachineGun
//=========================================================
BEGIN_DATADESC( CHLSelectFireMachineGun )

	DEFINE_FIELD( m_iBurstSize,		FIELD_INTEGER ),
	DEFINE_FIELD( m_iFireMode,		FIELD_INTEGER ),
	
	// Function pinters
	DEFINE_FUNCTION( BurstThink ),

END_DATADESC()



float CHLSelectFireMachineGun::GetBurstCycleRate( void )
{
	// this is the time it takes to fire an entire 
	// burst, plus whatever amount of delay we want
	// to have between bursts.
	return 0.5f;
}

float CHLSelectFireMachineGun::GetFireRate( void )
{
	switch( m_iFireMode )
	{
	case FIREMODE_FULLAUTO:
		// the time between rounds fired on full auto
		return 0.1f;	// 600 rounds per minute = 0.1 seconds per bullet
		break;

	case FIREMODE_3RNDBURST:
		// the time between rounds fired within a single burst
		return 0.1f;	// 600 rounds per minute = 0.1 seconds per bullet
		break;

	default:
		return 0.1f;
		break;
	}
}

bool CHLSelectFireMachineGun::Deploy( void )
{
	// Forget about any bursts this weapon was firing when holstered
	m_iBurstSize = 0;
	return BaseClass::Deploy();
}


//-----------------------------------------------------------------------------
// Purpose: 
//
//
//-----------------------------------------------------------------------------
void CHLSelectFireMachineGun::PrimaryAttack( void )
{
	if (m_bFireOnEmpty)
	{
		return;
	}
	switch( m_iFireMode )
	{
	case FIREMODE_FULLAUTO:
		BaseClass::PrimaryAttack();
		// Msg("%.3f\n", m_flNextPrimaryAttack.Get() );
		SetWeaponIdleTime( gpGlobals->curtime + 3.0f );
		break;

	case FIREMODE_3RNDBURST:
		m_iBurstSize = GetBurstSize();
		
		// Call the think function directly so that the first round gets fired immediately.
		BurstThink();
		SetThink( &CHLSelectFireMachineGun::BurstThink );
		m_flNextPrimaryAttack = gpGlobals->curtime + GetBurstCycleRate();
		m_flNextSecondaryAttack = gpGlobals->curtime + GetBurstCycleRate();

		// Pick up the rest of the burst through the think function.
		SetNextThink( gpGlobals->curtime + GetFireRate() );
		break;
	}

	CBasePlayer *pOwner = ToBasePlayer( GetOwner() );
	if ( pOwner )
	{
		m_iPrimaryAttacks++;
		gamestats->Event_WeaponFired( pOwner, true, GetClassname() );
	}
}

//-----------------------------------------------------------------------------
// Purpose: 
//
//
//-----------------------------------------------------------------------------
void CHLSelectFireMachineGun::SecondaryAttack( void )
{
	// change fire modes.

	switch( m_iFireMode )
	{
	case FIREMODE_FULLAUTO:
		//Msg( "Burst\n" );
		m_iFireMode = FIREMODE_3RNDBURST;
		WeaponSound(SPECIAL2);
		break;

	case FIREMODE_3RNDBURST:
		//Msg( "Auto\n" );
		m_iFireMode = FIREMODE_FULLAUTO;
		WeaponSound(SPECIAL1);
		break;
	}
	
	SendWeaponAnim( GetSecondaryAttackActivity() );

	m_flNextSecondaryAttack = gpGlobals->curtime + 0.3;

	CBasePlayer *pOwner = ToBasePlayer( GetOwner() );
	if ( pOwner )
	{
		m_iSecondaryAttacks++;
		gamestats->Event_WeaponFired( pOwner, false, GetClassname() );

#ifdef MAPBASE
		pOwner->SetAnimation( PLAYER_ATTACK2 );
#endif
	}
}

//-----------------------------------------------------------------------------
// Purpose: 
//
//
//-----------------------------------------------------------------------------
void CHLSelectFireMachineGun::BurstThink( void )
{
	CHLMachineGun::PrimaryAttack();

	m_iBurstSize--;

	if( m_iBurstSize == 0 )
	{
		// The burst is over!
		SetThink(NULL);

		// idle immediately to stop the firing animation
		SetWeaponIdleTime( gpGlobals->curtime );
		return;
	}

	SetNextThink( gpGlobals->curtime + GetFireRate() );
}

//-----------------------------------------------------------------------------
// Purpose: 
//
//
//-----------------------------------------------------------------------------
void CHLSelectFireMachineGun::WeaponSound( WeaponSound_t shoot_type, float soundtime /*= 0.0f*/ )
{
	if (shoot_type == SINGLE)
	{
		switch( m_iFireMode )
		{
		case FIREMODE_FULLAUTO:
			BaseClass::WeaponSound( SINGLE, soundtime );
			break;

		case FIREMODE_3RNDBURST:
			if( m_iBurstSize == GetBurstSize() && m_iClip1 >= m_iBurstSize )
			{
				// First round of a burst, and enough bullets remaining in the clip to fire the whole burst
				BaseClass::WeaponSound( BURST, soundtime );
			}
			else if( m_iClip1 < m_iBurstSize )
			{
				// Not enough rounds remaining in the magazine to fire a burst, so play the gunshot
				// sounds individually as each round is fired.
				BaseClass::WeaponSound( SINGLE, soundtime );
			}

			break;
		}
		return;
	}

	BaseClass::WeaponSound( shoot_type, soundtime );
}

// BUGBUG: These need to be rethought
//-----------------------------------------------------------------------------
int CHLSelectFireMachineGun::WeaponRangeAttack1Condition( float flDot, float flDist )
{
	if (m_iClip1 <=0)
	{
		return COND_NO_PRIMARY_AMMO;
	}
	else if ( flDist < m_fMinRange1) 
	{
		return COND_TOO_CLOSE_TO_ATTACK;
	}
	else if (flDist > m_fMaxRange1) 
	{
		return COND_TOO_FAR_TO_ATTACK;
	}
	else if (flDot < 0.5)	// UNDONE: Why check this here? Isn't the AI checking this already?
	{
		return COND_NOT_FACING_ATTACK;
	}

	return COND_CAN_RANGE_ATTACK1;
}

//-----------------------------------------------------------------------------
int CHLSelectFireMachineGun::WeaponRangeAttack2Condition( float flDot, float flDist )
{
	return COND_NONE; // FIXME: disabled for now

	// m_iClip2 == -1 when no secondary clip is used
	if ( m_iClip2 == 0 && UsesSecondaryAmmo() )
	{
		return COND_NO_SECONDARY_AMMO;
	}
	else if ( flDist < m_fMinRange2 )
	{
		// Don't return	COND_TOO_CLOSE_TO_ATTACK only for primary attack
		return COND_NONE;
	}
	else if (flDist > m_fMaxRange2 )
	{
		// Don't return COND_TOO_FAR_TO_ATTACK only for primary attack
		return COND_NONE;
	}
	else if ( flDot < 0.5 ) // UNDONE: Why check this here? Isn't the AI checking this already?
	{
		return COND_NOT_FACING_ATTACK;
	}

	return COND_CAN_RANGE_ATTACK2;
}

//-----------------------------------------------------------------------------
// Purpose: Constructor
//-----------------------------------------------------------------------------
CHLSelectFireMachineGun::CHLSelectFireMachineGun( void )
{
	m_fMinRange1	= 65;
	m_fMinRange2	= 65;
	m_fMaxRange1	= 1024;
	m_fMaxRange2	= 1024;
	m_iFireMode		= FIREMODE_FULLAUTO;
}
