#ifndef EZ2VR_SHARED_BRIDGE_H
#define EZ2VR_SHARED_BRIDGE_H

#ifdef EZ2_VR
#include <stdint.h>

// Single-player game thread only. The command number is a lookup key, not a CUserCmd extension.
typedef struct EZ2VR_WeaponPoseV2
{
	int32_t commandNumber;
	int32_t weaponEntry;
	int32_t weaponSerial;
	int32_t tracked;
	float muzzleOrigin[3];
	float muzzleForward[3];
	float handOrigin[3];
	float handForward[3];
	float handVelocity[3];
} EZ2VR_WeaponPoseV2;

typedef int ( __cdecl *EZ2VR_ReadWeaponPoseV2Fn )( int32_t commandNumber, uint32_t outputSize, EZ2VR_WeaponPoseV2 *output );

enum
{
	EZ2VR_HAND_TRACKED = 1,
	EZ2VR_HAND_GRIP = 2,
	EZ2VR_HAND_WORLD_GRAB = 4,
	EZ2VR_HAND_VR_SESSION = 8,
	EZ2VR_HAND_WEAPON_SUPPORT = 16,
	EZ2VR_HAND_TRIGGER = 32,
};

enum
{
	HAND_LEFT = 0,
	HAND_RIGHT = 1,
};

enum VRHandGrabState_t
{
	HAND_EMPTY = 0,       // Nothing highlighted or held
	HAND_HOVERING,        // Valid target in grab radius, waiting for Grip input
	HAND_HOLDING_PROP,    // Actively holding a CPhysicsProp / physics entity
	HAND_HOLDING_WEAPON   // Hand is occupied by an equipped weapon (blocks grabbing unless holstered)
};

enum
{
	EZ2VR_PISTOL_PHYSICAL = 1,
	EZ2VR_PISTOL_CHAMBERED = 2,
	EZ2VR_PISTOL_SHOT_STEP = 4,
	EZ2VR_PISTOL_DISPLAY_MASK = 0xff,
};

typedef struct EZ2VR_HandSampleV1
{
	uint32_t flags;
	float origin[3];
	float angles[3];
	float velocity[3];
} EZ2VR_HandSampleV1;

typedef struct EZ2VR_HandsV1
{
	int32_t commandNumber;
	int32_t dominantHand;
	EZ2VR_HandSampleV1 hands[2];
} EZ2VR_HandsV1;

typedef int ( __cdecl *EZ2VR_ReadHandsV1Fn )( int32_t commandNumber, uint32_t outputSize, EZ2VR_HandsV1 *output );
typedef int ( __cdecl *EZ2VR_ReadPouchPosV1Fn )( float outPos[3] );

#ifdef __cplusplus
static_assert( sizeof( EZ2VR_WeaponPoseV2 ) == 76, "EZ2VR WeaponPose v2 ABI" );
static_assert( sizeof( EZ2VR_HandsV1 ) == 88, "EZ2VR Hands v1 ABI" );
#endif
#endif

#endif
