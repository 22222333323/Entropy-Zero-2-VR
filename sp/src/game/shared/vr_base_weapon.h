#ifndef EZ2VR_BASE_WEAPON_H
#define EZ2VR_BASE_WEAPON_H
#ifdef _WIN32
#pragma once
#endif

#ifdef EZ2_VR

#include "mathlib/vector.h"
#include "mathlib/mathlib.h"

// Core VR weapon specification constants
constexpr float VR_FOREGRIP_GRAB_RADIUS    = 12.0f;  // Off-hand Grip radius around foregrip_attach
constexpr float VR_TWO_HAND_RECOIL_SCALE   = 0.50f;  // 50% recoil reduction when stabilized two-handed
constexpr float VR_SLIDE_CHAMBER_THRESHOLD = 0.85f;  // Pull slide/bolt/string past 0.85 to chamber/cock
constexpr float VR_GRENADE_PIN_PULL_DIST   = 4.0f;   // Pull grenade pin > 4.0 units to arm fuse/portal
constexpr float VR_MELEE_SWING_SPEED       = 120.0f; // Controller swing speed > 120 units/sec for stunstick
constexpr float VR_HK_SLAP_SPEED           = 75.0f;  // Off-hand downward/inward slap speed for MP5K bolt
constexpr float VR_CYLINDER_FLICK_SPEED    = 180.0f; // Dominant wrist angular velocity (deg/s) to snap .357 shut

enum EZ2VR_PouchZone_t
{
	VR_POUCH_NONE = 0,
	VR_POUCH_HIP_CHEST,     // Hip and chest ammo pouches (magazines, cells, shells, speedloader)
	VR_POUCH_SHOULDER_HIP,  // Shoulder and hip pouches (crossbow bolts)
	VR_POUCH_BACK_HIP,      // Over-shoulder/back and hip pouches (RPG rockets)
};

enum EZ2VR_WeaponEvent_t
{
	EZ2VR_EVENT_NONE = 0,
	EZ2VR_EVENT_MAG_INSERT = 1,
	EZ2VR_EVENT_MAG_EJECT = 2,
	EZ2VR_EVENT_RACK_CHAMBER = 3,
	EZ2VR_EVENT_PULSE_RECHARGE = 4,
	EZ2VR_EVENT_HK_SLAP = 5,
	EZ2VR_EVENT_PIN_PULL = 6,
	EZ2VR_EVENT_CYLINDER_SNAP = 7,
};

// Unified 26-bit physical VR weapon state replicated on CBaseCombatWeapon::m_iVRPhysState
constexpr int EZ2VR_PHYS_TRAVEL_MASK       = 0xFF;        // Bits 0..7: 0=rest; 1..255 => pose 0.0..1.0
constexpr int EZ2VR_PHYS_MAG_PRESENT       = 1 << 8;      // Bit 8: mag / cell / bolt / rocket / rounds / pin present
constexpr int EZ2VR_PHYS_CHAMBERED         = 1 << 9;      // Bit 9: chambered / cocked / primed / cover open
constexpr int EZ2VR_PHYS_ACTIVE            = 1 << 10;     // Bit 10: physical VR weapon active on server
constexpr int EZ2VR_PHYS_SLIDE_LOCKED      = 1 << 11;     // Bit 11: slide/bolt locked back (pose = 1.0)
constexpr int EZ2VR_PHYS_TWO_HANDED        = 1 << 12;     // Bit 12: off-hand foregrip stabilization active
constexpr int EZ2VR_PHYS_NEEDS_2H          = 1 << 13;     // Bit 13: requires two-handed grip to fire (e.g. AR2 Proto)
constexpr int EZ2VR_PHYS_SHOT_SHIFT        = 14;          // Bits 14..18: 5-bit wrapping shot serial (0..31)
constexpr int EZ2VR_PHYS_SHOT_MASK         = 0x1F << EZ2VR_PHYS_SHOT_SHIFT;
constexpr int EZ2VR_PHYS_EVENT_KIND_SHIFT  = 19;          // Bits 19..21: 3-bit EZ2VR_WeaponEvent_t
constexpr int EZ2VR_PHYS_EVENT_KIND_MASK   = 0x07 << EZ2VR_PHYS_EVENT_KIND_SHIFT;
constexpr int EZ2VR_PHYS_EVENT_SER_SHIFT   = 22;          // Bits 22..25: 4-bit wrapping event serial (0..15)
constexpr int EZ2VR_PHYS_EVENT_SER_MASK    = 0x0F << EZ2VR_PHYS_EVENT_SER_SHIFT;
constexpr int EZ2VR_PHYS_TOTAL_BITS        = 26;

struct VRWeaponConfig_t
{
	const char *classname;
	const char *vrModel;           // Decompiled, arm-stripped, pose-parameterized EZ2 VR model
	const char *magModel;          // Standalone prop_vr_magazine model under models/weapons/vr_mags/
	const char *spentModel;        // Spent hull / casing model (optional)
	const char *liveModel;         // Live ejected round model (optional)
	const char *poseParamName;     // $poseparameter name: slide_progress, pump_progress, cylinder_open, string_pull, pin_pull, cover_open
	const char *bodygroupName;     // $bodygroup name: "mag" or "pin"

	bool bHasForegrip;
	bool bPumpIsForegrip;          // SPAS-12: gripping pump stabilizes aim AND pumps
	bool bRequiresTwoHand;         // AR2 Prototype: requires two-handed grip
	bool bRequiresRack;            // Requires slide/bolt/pump/string/vent rack
	bool bSlideLocksOnEmpty;       // Locks slide/bolt back at 1.0 when running dry
	bool bSupportsBoltRelease;     // Can drop locked-back slide via Bolt Release button
	bool bSupportsHKSlap;          // MP5K: off-hand velocity slap closes locked bolt
	bool bAutoCyclesReceiver;      // AR2: inserting cell automatically cycles top receiver cover
	bool bHasUnderbarrelTrigger;   // SMG1: off-hand trigger fires underbarrel grenade while braced
	bool bHasPinPrime;             // Frag / Xen Relay Grenade: off-hand pin pull (> 4.0u) to arm
	bool bHasCoverFlip;            // SLAM: off-hand thumb/trigger flips open arming cover
	bool bMeleeVelocitySweep;      // Stunstick / Crowbar: velocity-based sweep (> 120 u/s)

	EZ2VR_PouchZone_t pouchZone;
	int iRoundsPerDraw;            // 0 = full mag up to MaxClip1; 1 = single shell/bolt/rocket; 6 = .357 speedloader
	float flHalfHeight;            // Spawn hull half-height for prop_vr_magazine
	float flRackTravel;            // Physical pull travel in Hammer units
	float flRecoilScaleTwoHanded;  // 0.50f = 50% recoil reduction

	Vector vecForegripLocal;       // Model-space fallback for foregrip_attach
	Vector vecMagWellLocal;        // Model-space fallback for mag_well
	Vector vecSlideGrabLocal;      // Model-space fallback for slide_grab
	Vector vecGripOffsetPos;       // Default per-weapon grip position offset
	QAngle angGripOffsetAng;       // Default per-weapon grip angle offset
};

// Shared base interface inherited by CBaseCombatWeapon (client and server).
class CBaseVRWeapon
{
public:
	CBaseVRWeapon();
	virtual ~CBaseVRWeapon() {}

	void VRInitWeaponConfig( const char *classname );
	const VRWeaponConfig_t *GetVRConfig() const { return m_pVRConfig; }

	bool HasVRForegrip() const { return m_bHasForegrip; }
	bool IsVRTwoHanded() const { return m_bTwoHandedActive; }
	void SetVRTwoHanded( bool bActive ) { m_bTwoHandedActive = bActive; }

	// Returns 0.5f when two-handed foregrip stabilization is active, 1.0f otherwise.
	float GetVRRecoilMultiplier() const;

	bool IsVRChambered() const { return m_bChambered; }
	void SetVRChambered( bool bChambered ) { m_bChambered = bChambered; }

	bool IsVRMagazineInserted() const { return m_bMagazineInserted; }
	void SetVRMagazineInserted( bool bInserted ) { m_bMagazineInserted = bInserted; }

	bool IsVRSlideLockedBack() const { return m_bSlideLockedBack; }
	void SetVRSlideLockedBack( bool bLocked );

	float GetVRSlideProgress() const { return m_flSlideProgress; }
	void SetVRSlideProgress( float flProgress );

	// Compute dominant-hand weapon root world transform applying per-weapon & ConVar grip offsets.
	void ComputeVRGripPose( const matrix3x4_t &handWorld, matrix3x4_t &outWeaponRoot ) const;

	static const VRWeaponConfig_t *FindVRWeaponConfig( const char *classname );
	static void GetGlobalVRGripOffset( Vector &outPos, QAngle &outAng );

protected:
	const VRWeaponConfig_t *m_pVRConfig;
	bool m_bHasForegrip;
	bool m_bTwoHandedActive;
	bool m_bChambered;
	bool m_bMagazineInserted;
	bool m_bSlideLockedBack;
	float m_flSlideProgress;
	Vector m_vecVRGripOffsetPos;
	QAngle m_angVRGripOffsetAng;
};

#endif // EZ2_VR
#endif // EZ2VR_BASE_WEAPON_H
