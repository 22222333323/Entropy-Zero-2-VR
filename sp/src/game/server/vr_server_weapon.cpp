#include "cbase.h"
#ifdef EZ2_VR
#include "vr_server_weapon.h"
#include "vr_shared_bridge.h"
#include "player.h"
#include "usercmd.h"
#include "gamerules.h"
#pragma warning( push )
#pragma warning( disable : 4005 )
#include <windows.h>
#pragma warning( pop )
#include "tier0/memdbgon.h"

EZ2VR_AimResult EZ2VR_ResolveWeaponAim( CBaseCombatWeapon *weapon, CBasePlayer *player,
	Vector &origin, Vector &forward, Vector *throwVelocity )
{
	if ( !player || !player->GetCurrentCommand() )
		return EZ2VR_AIM_STOCK;
	return EZ2VR_ResolveWeaponAimForCommand( weapon, player, player->GetCurrentCommand()->command_number,
		origin, forward, throwVelocity );
}

EZ2VR_AimResult EZ2VR_ResolveWeaponAimForCommand( CBaseCombatWeapon *weapon, CBasePlayer *player,
	int commandNumber, Vector &origin, Vector &forward, Vector *throwVelocity )
{
	if ( !weapon || !player || g_pGameRules->IsMultiplayer() || player != UTIL_GetLocalPlayer() ||
		player->GetActiveWeapon() != weapon || commandNumber <= 0 )
		return EZ2VR_AIM_STOCK;

	const HMODULE client = GetModuleHandleA( "client.dll" );
	const auto readPose = client ? reinterpret_cast<EZ2VR_ReadWeaponPoseV2Fn>( GetProcAddress( client, "EZ2VR_ReadWeaponPoseV2" ) ) : nullptr;
	EZ2VR_WeaponPoseV2 pose = {};
	if ( !readPose || !readPose( commandNumber, sizeof( pose ), &pose ) )
		return EZ2VR_AIM_STOCK;

	const int serial = weapon->GetRefEHandle().GetSerialNumber() & ( ( 1 << NUM_NETWORKED_EHANDLE_SERIAL_NUMBER_BITS ) - 1 );
	if ( pose.commandNumber != commandNumber || pose.weaponEntry != weapon->entindex() || pose.weaponSerial != serial ||
		!pose.tracked || !player->IsAlive() || player->GetVehicle() )
		return EZ2VR_AIM_BLOCKED;

	const float *const o = throwVelocity ? pose.handOrigin : pose.muzzleOrigin;
	const float *const f = throwVelocity ? pose.handForward : pose.muzzleForward;
	origin.Init( o[0], o[1], o[2] );
	forward.Init( f[0], f[1], f[2] );
	const Vector start = player->Weapon_ShootPosition();
	if ( !origin.IsValid() || !forward.IsValid() || origin.DistToSqr( start ) > Square( 72.0f ) ||
		fabsf( forward.LengthSqr() - 1.0f ) > 0.05f )
		return EZ2VR_AIM_BLOCKED;

	trace_t obstruction;
	UTIL_TraceLine( start, origin, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &obstruction );
	if ( obstruction.DidHit() )
		return EZ2VR_AIM_BLOCKED;

	if ( throwVelocity )
	{
		throwVelocity->Init( pose.handVelocity[0], pose.handVelocity[1], pose.handVelocity[2] );
		if ( !throwVelocity->IsValid() || throwVelocity->LengthSqr() > Square( 600.0f ) )
			return EZ2VR_AIM_BLOCKED;
	}
	return EZ2VR_AIM_TRACKED;
}

EZ2VR_AimResult EZ2VR_SetupWeaponAim( CBaseCombatWeapon *weapon, CBasePlayer *player,
	Vector &origin, Vector &forward, float autoAimScale )
{
	const EZ2VR_AimResult aim = EZ2VR_ResolveWeaponAim( weapon, player, origin, forward );
	if ( aim == EZ2VR_AIM_STOCK )
	{
		origin = player->Weapon_ShootPosition();
		forward = player->GetAutoaimVector( autoAimScale );
	}
	return aim;
}
#endif
