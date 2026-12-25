#ifndef EZ2VR_HAND_GRAB_H
#define EZ2VR_HAND_GRAB_H

#ifdef EZ2_VR
#include "vr_magazine_profiles.h"
#include "vr_shared_bridge.h"

class CBaseEntity;
class CBasePlayer;
class CHL2_Player;
class CBaseCombatWeapon;
class CGrabController;
class CUserCmd;
class IPhysicsObject;
class Vector;
class QAngle;

constexpr int VR_HAND_VEL_HISTORY_SIZE = 6;

struct VRHandPoseSample_t
{
	Vector pos;
	QAngle ang;
	float time;
	bool valid;
};

struct VRHandState_t
{
	int handIndex;                    // 0 = Left, 1 = Right
	Vector worldPos;                  // 6DoF controller world origin
	QAngle worldAng;                  // 6DoF controller world angles
	Vector linearVelocity;            // Smoothed controller velocity (units/sec)
	AngularImpulse angularVelocity;   // Smoothed controller angular velocity (deg/sec)

	VRHandGrabState_t state;
	EHANDLE hHoveredEntity;           // Closest valid entity inside grab radius
	EHANDLE hHeldEntity;              // Currently grabbed entity
	CGrabController *pGrabController; // Dedicated physics spring controller per hand
	bool bGripPressed;                // Current frame digital/threshold grip state
	bool bGripJustPressed;            // Rising edge trigger
	bool bGripJustReleased;           // Falling edge trigger

	// Trigger state for separated world +use
	bool bTriggerPressed;
	bool bTriggerJustPressed;
	bool bTriggerJustReleased;
	EHANDLE hTriggerUseEntity;

	// Rolling pose history for smoothed linear & angular throw velocity
	VRHandPoseSample_t poseHistory[VR_HAND_VEL_HISTORY_SIZE];
	int poseHistoryHead;
	int poseHistoryCount;

	// Internal tracking & offhand reload-racking state
	bool bTracked;
	bool bClaimedGrip;
	bool bSlideHeld;
	bool bSlideAttempted;
	bool bSlideRacked;
	float flSlideStart;
	float flSlideTravel;

	// Distance magnet-pull flight state (server-only, non-networked)
	EHANDLE hMagnetEntity;
	float flMagnetStartTime;
	bool bMagnetIsProp;
	int iMagnetSavedCollisionGroup;
};

enum EZ2VR_MagazineAction
{
	EZ2VR_EJECT_MAG,
	EZ2VR_CHECK_INSERT,
	EZ2VR_INSERT_MAG,
	EZ2VR_RACK_BACK,
	EZ2VR_RACK_FORWARD,
	EZ2VR_BOLT_RELEASE,
	EZ2VR_HK_SLAP,
	EZ2VR_TOGGLE_CYLINDER,
	EZ2VR_CLOSE_CYLINDER,
	EZ2VR_DUMP_CYLINDER,
	EZ2VR_PIN_PULL,
	EZ2VR_FLIP_COVER,
};
constexpr int EZ2VR_EJECTED_LIVE_ROUND = -1;
constexpr int EZ2VR_EJECTED_SPENT_HULL = -2;

struct CEZ2VRScopedScriptedPickup
{
	CEZ2VRScopedScriptedPickup();
	~CEZ2VRScopedScriptedPickup();
	bool m_prev;
};

void EZ2VR_InitHandStates( VRHandState_t hands[2] );
void EZ2VR_ShutdownHandStates( CHL2_Player *player, VRHandState_t hands[2] );
void EZ2VR_UpdateHandGrabs( CBasePlayer &player, CUserCmd &cmd );
void EZ2VR_PlayerPostThink( CHL2_Player &player );
bool EZ2VR_CanHandGrabEntity( CBaseEntity *pEnt, VRHandState_t &hand, CHL2_Player &player );

CBaseEntity *EZ2VR_GetPlayerHeldEntity( CBasePlayer *pPlayer );
bool EZ2VR_IsPlayerHoldingEntity( CBasePlayer *pPlayer, CBaseEntity *pEnt );
float EZ2VR_GetHeldObjectMass( CBasePlayer *pPlayer, IPhysicsObject *pHeldObject );
void EZ2VR_ForceDropHeldObjects( CBasePlayer *pPlayer, CBaseEntity *pOnlyIfHoldingThis = nullptr );
bool EZ2VR_ShouldBlockAutoTouch( CBasePlayer *pPlayer );

bool EZ2VR_HasLocalVRSession();
bool EZ2VR_IsRackingWeapon( const CBaseCombatWeapon *weapon );
float EZ2VR_GetWeaponRackTravel( const CBaseCombatWeapon *weapon );
bool EZ2VR_IsWeaponTwoHanded( const CBaseCombatWeapon *weapon );
bool EZ2VR_IsOffhandTriggerJustPressed( const CBasePlayer *player );
const EZ2VR_MagazineProfile *EZ2VR_PhysicalMagazineProfile( CBaseCombatWeapon *weapon, CBasePlayer *player );
bool EZ2VR_ApplyMagazineAction( CBaseCombatWeapon *weapon, CBasePlayer &player,
	EZ2VR_MagazineAction action, const Vector &origin, const QAngle &rotation, int rounds = 0 );
void EZ2VR_PrecacheReloadProps( const char *classname );
bool EZ2VR_EjectReloadProp( const EZ2VR_MagazineProfile &profile, int ammoType, int rounds,
	const Vector &origin, const QAngle &rotation );
bool EZ2VR_ConsumeKickRequest();
bool EZ2VR_GetVRKickAim( Vector &origin, Vector &direction );
#endif

#endif
