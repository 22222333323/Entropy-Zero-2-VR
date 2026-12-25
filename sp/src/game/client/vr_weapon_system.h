#ifndef EZ2VR_WEAPON_SYSTEM_H
#define EZ2VR_WEAPON_SYSTEM_H

#ifdef EZ2_VR
class C_BaseCombatWeapon;
class CUserCmd;
struct EZ2VR_InputState;
struct matrix3x4_t;

int EZ2VR_WeaponHand();
bool EZ2VR_PhysicalMagazineRequested( const char *classname = nullptr );
bool EZ2VR_CanSelectEmptyMagazineWeapon( const C_BaseCombatWeapon *weapon );
int EZ2VR_GetPistolDisplay( const C_BaseCombatWeapon *weapon );
int EZ2VR_GetPulseVentDisplay( const C_BaseCombatWeapon *weapon );
int EZ2VR_GetPulseShotSerial( const C_BaseCombatWeapon *weapon );
bool EZ2VR_IsRocketLoaded( const C_BaseCombatWeapon *weapon );
void EZ2VR_UpdateTrackedWeapon( const matrix3x4_t *hand );
int EZ2VR_UpdateWeaponSupportInput( CUserCmd &cmd, const EZ2VR_InputState *input );
int EZ2VR_GetWeaponSupportPose( Vector &anchor, matrix3x4_t &dominantGrip );
int EZ2VR_GetWeaponSupportMatrix( matrix3x4_t &supportHandWorld, matrix3x4_t &dominantGrip, float &fingerCurl,
	float outDomFingers[5] = nullptr, bool triggerDown = false );
bool EZ2VR_GetWeaponGripMatrix( matrix3x4_t &dominantGrip, float outDomFingers[5] = nullptr, bool triggerDown = false );
int EZ2VR_GetPulseVentAnchor( Vector &anchor );
void EZ2VR_DrawTrackedWeapon();
bool EZ2VR_GetWeaponHudAnchor( Vector &anchor );
void EZ2VR_ReleaseTrackedWeapon();
void EZ2VR_PublishWeaponCommand( CUserCmd &cmd, bool inputActive );
bool EZ2VR_ReplacesPistolViewModel( const C_BaseCombatWeapon *weapon );
bool EZ2VR_ReplacesWeaponViewModel( const C_BaseCombatWeapon *weapon );
#endif

#endif
