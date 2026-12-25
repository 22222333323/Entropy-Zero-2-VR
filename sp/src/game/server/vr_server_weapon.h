#ifndef EZ2VR_SERVER_WEAPON_H
#define EZ2VR_SERVER_WEAPON_H

#ifdef EZ2_VR
class CBaseCombatWeapon;
class CBasePlayer;
class Vector;

enum EZ2VR_AimResult
{
	EZ2VR_AIM_STOCK,
	EZ2VR_AIM_TRACKED,
	EZ2VR_AIM_BLOCKED
};

// For discrete attacks processed in the local player's current command only.
EZ2VR_AimResult EZ2VR_ResolveWeaponAim( CBaseCombatWeapon *weapon, CBasePlayer *player,
	Vector &origin, Vector &forward, Vector *throwVelocity = nullptr );
EZ2VR_AimResult EZ2VR_ResolveWeaponAimForCommand( CBaseCombatWeapon *weapon, CBasePlayer *player,
	int commandNumber, Vector &origin, Vector &forward, Vector *throwVelocity = nullptr );
EZ2VR_AimResult EZ2VR_SetupWeaponAim( CBaseCombatWeapon *weapon, CBasePlayer *player,
	Vector &origin, Vector &forward, float autoAimScale );
#endif

#endif
