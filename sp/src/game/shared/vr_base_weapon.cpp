#include "cbase.h"
#ifdef EZ2_VR
#include "vr_base_weapon.h"
#include "tier1/convar.h"
#include "tier0/memdbgon.h"

#ifdef CLIENT_DLL
ConVar vr_grip_offset_pos( "vr_grip_offset_pos", "0 0 0", FCVAR_ARCHIVE,
	"Additional local XYZ grip position offset (Hammer units) applied to VR weapons." );
ConVar vr_grip_offset_ang( "vr_grip_offset_ang", "0 0 0", FCVAR_ARCHIVE,
	"Additional local Pitch Yaw Roll grip angle offset (degrees) applied to VR weapons." );
#else
ConVar vr_ar2_proto_require_twohand( "vr_ar2_proto_require_twohand", "1", FCVAR_ARCHIVE,
	"Require two-handed foregrip stabilization to fire the Prototype AR2 in VR." );
#endif

namespace
{
	static void ParseVec3String( const char *str, float out[3] )
	{
		out[0] = out[1] = out[2] = 0.0f;
		if ( !str || !str[0] )
			return;
		float a = 0.0f, b = 0.0f, c = 0.0f;
		const int n = sscanf( str, "%f %f %f", &a, &b, &c );
		if ( n >= 1 && IsFinite( a ) ) out[0] = clamp( a, -180.0f, 180.0f );
		if ( n >= 2 && IsFinite( b ) ) out[1] = clamp( b, -180.0f, 180.0f );
		if ( n >= 3 && IsFinite( c ) ) out[2] = clamp( c, -180.0f, 180.0f );
	}

	// Authoritative VR weapon configurations aligned with compiled scaled models in vr_weapons_rig_manifest.json.
	static const VRWeaponConfig_t kVRWeaponConfigs[] =
	{
		// 1. 9mm USP Match (1.28x — supports two-handed cupped pistol grip)
		{
			"weapon_pistol",
			"models/vr_weapons/vr_pistol.mdl",
			"models/weapons/vr_mags/vr_pistol_mag.mdl",
			nullptr,
			"models/weapons/vr_mags/vr_pistol_round.mdl",
			"slide_progress", "mag",
			true,  false, false, true,  true,  true,  false, false, false, false, false, false,
			VR_POUCH_HIP_CHEST, 0, 3.2f, 2.624f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 1.2f, 0.0f, -1.6f ),
			Vector( 0.0f, 0.0f, -3.200f ),
			Vector( 2.199f, 0.184f, 4.086f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 2. Prototype Gauss Pistol (1.28x — supports two-handed cupped pistol grip)
		{
			"weapon_pulsepistol",
			"models/vr_weapons/vr_pulsepistol.mdl",
			nullptr, nullptr, nullptr,
			"slide_progress", nullptr,
			true,  false, false, true,  true,  false, false, false, false, false, false, false,
			VR_POUCH_NONE, 0, 0.0f, 2.880f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 1.2f, 0.0f, -1.6f ),
			Vector( 0, 0, 0 ),
			Vector( 2.327f, 0.184f, 4.150f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 3. Colt Python .357 (1.28x — supports two-handed revolver grip)
		{
			"weapon_357",
			"models/vr_weapons/vr_357.mdl",
			"models/weapons/vr_mags/vr_357_speedloader.mdl",
			"models/weapons/vr_mags/vr_357_case.mdl",
			"models/weapons/vr_mags/vr_357_round.mdl",
			"cylinder_open", "mag",
			true,  false, false, false, false, false, false, false, false, false, false, false,
			VR_POUCH_HIP_CHEST, 6, 1.3f, 0.0f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 1.6f, 0.0f, -1.4f ),
			Vector( 4.079f, 1.908f, 2.146f ),
			Vector( 4.079f, 1.908f, 2.146f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 4. MP7 (weapon_smg1 — Workshop 3454702027 Tactical MP7, 1.24x)
		{
			"weapon_smg1",
			"models/vr_weapons/vr_smg1.mdl",
			"models/weapons/vr_mags/vr_smg1_mag.mdl",
			nullptr,
			"models/weapons/vr_mags/vr_pistol_round.mdl",
			"slide_progress", "mag",
			true,  false, false, true,  true,  true,  false, false, true,  false, false, false,
			VR_POUCH_HIP_CHEST, 0, 3.2f, 3.100f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 10.044f, 0.0f, 0.620f ),
			Vector( 1.079f, 0.0f, -2.505f ),
			Vector( -6.825f, 0.010f, 5.346f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 5. MP5SD (weapon_smg2 — Workshop 3458415320 Tactical MP5SD, 1.22x)
		{
			"weapon_smg2",
			"models/vr_weapons/vr_smg2.mdl",
			"models/weapons/vr_mags/vr_smg2_mag.mdl",
			nullptr,
			"models/weapons/vr_mags/vr_pistol_round.mdl",
			"slide_progress", "mag",
			true,  false, false, true,  true,  true,  true,  false, false, false, false, false,
			VR_POUCH_HIP_CHEST, 0, 3.2f, 3.172f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 14.152f, 0.0f, 4.636f ),
			Vector( 8.052f, 0.0f, -0.976f ),
			Vector( 13.298f, 1.464f, 7.137f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 6. SPAS-12 Shotgun (1.26x, auto-inherits Workshop 3519570342 textures + reflex hood)
		{
			"weapon_shotgun",
			"models/vr_weapons/vr_shotgun.mdl",
			"models/weapons/vr_mags/vr_shotgun_shell.mdl",
			"models/weapons/vr_mags/vr_shotgun_hull.mdl",
			"models/weapons/vr_mags/vr_shotgun_shell.mdl",
			"pump_progress", nullptr,
			true,  true,  false, true,  false, false, false, false, false, false, false, false,
			VR_POUCH_HIP_CHEST, 1, 1.0f, 6.552f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 17.846f, 0.040f, 3.569f ),
			Vector( 4.722f, 0.0f, 2.510f ),
			Vector( 17.846f, 0.040f, 3.569f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 7. Standard OSIPR (weapon_ar2, 1.22x)
		{
			"weapon_ar2",
			"models/vr_weapons/vr_ar2.mdl",
			"models/weapons/vr_mags/vr_ar2_cell.mdl",
			nullptr, nullptr,
			"slide_progress", "mag",
			true,  false, false, false, false, false, false, true,  false, false, false, false,
			VR_POUCH_HIP_CHEST, 0, 3.2f, 3.904f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 19.276f, 0.0f, 0.366f ),
			Vector( 12.078f, 1.891f, 2.440f ),
			Vector( 4.262f, -0.366f, 8.377f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 8. Prototype Pulse Rifle (weapon_ar2_proto, 1.22x)
		{
			"weapon_ar2_proto",
			"models/vr_weapons/vr_ar2_proto.mdl",
			"models/weapons/vr_mags/vr_ar2_cell.mdl",
			nullptr, nullptr,
			"slide_progress", "mag",
			true,  false, true,  true,  true,  true,  false, false, false, false, false, false,
			VR_POUCH_HIP_CHEST, 0, 3.2f, 3.904f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 19.276f, 0.0f, 0.366f ),
			Vector( 12.078f, 1.891f, 2.440f ),
			Vector( 19.018f, 1.386f, 5.561f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 9. Rebel Crossbow (1.20x)
		{
			"weapon_crossbow",
			"models/vr_weapons/vr_crossbow.mdl",
			"models/weapons/vr_mags/vr_crossbow_bolt.mdl",
			nullptr, nullptr,
			"string_pull", "mag",
			true,  false, false, true,  false, false, false, false, false, false, false, false,
			VR_POUCH_SHOULDER_HIP, 1, 1.0f, 11.040f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 15.360f, 0.0f, 0.240f ),
			Vector( 16.800f, 0.0f, 4.901f ),
			Vector( 14.375f, 0.0f, 4.839f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 10. Rebel RPG (1.15x)
		{
			"weapon_rpg",
			"models/vr_weapons/vr_rpg.mdl",
			"models/weapons/vr_mags/vr_rpg_rocket.mdl",
			nullptr, nullptr,
			nullptr, "mag",
			true,  false, false, false, false, false, false, false, false, false, false, false,
			VR_POUCH_BACK_HIP, 1, 2.2f, 0.0f, VR_TWO_HAND_RECOIL_SCALE,
			Vector( 12.420f, 0.0f, 2.760f ),
			Vector( 17.219f, 0.0f, 7.656f ),
			Vector( 0, 0, 0 ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 11. Frag Grenade (1.26x)
		{
			"weapon_frag",
			"models/vr_weapons/vr_frag.mdl",
			nullptr, nullptr, nullptr,
			"pin_pull", "pin",
			true,  false, false, false, false, false, false, false, false, true,  false, false,
			VR_POUCH_NONE, 0, 0.0f, 5.670f, 1.0f,
			Vector( 0.0f, 0.0f, -1.6f ),
			Vector( 0, 0, 0 ),
			Vector( 0.203f, 1.873f, 5.454f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 12. Xen Relay Grenade (weapon_hopwire, 1.26x)
		{
			"weapon_hopwire",
			"models/vr_weapons/vr_hopwire.mdl",
			nullptr, nullptr, nullptr,
			"pin_pull", "pin",
			true,  false, false, false, false, false, false, false, false, true,  false, false,
			VR_POUCH_NONE, 0, 0.0f, 5.670f, 1.0f,
			Vector( 0.0f, 0.0f, -1.6f ),
			Vector( 0, 0, 0 ),
			Vector( 0.537f, -2.097f, 3.942f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 12b. Endgame Xen Grenade alias (1.26x)
		{
			"weapon_endgame",
			"models/vr_weapons/vr_hopwire.mdl",
			nullptr, nullptr, nullptr,
			"pin_pull", "pin",
			true,  false, false, false, false, false, false, false, false, true,  false, false,
			VR_POUCH_NONE, 0, 0.0f, 5.670f, 1.0f,
			Vector( 0.0f, 0.0f, -1.6f ),
			Vector( 0, 0, 0 ),
			Vector( 0.537f, -2.097f, 3.942f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 13. S.L.A.M (1.26x)
		{
			"weapon_slam",
			"models/vr_weapons/vr_slam.mdl",
			nullptr, nullptr, nullptr,
			"cover_open", nullptr,
			true,  false, false, false, false, false, false, false, false, false, true,  false,
			VR_POUCH_NONE, 0, 0.0f, 0.0f, 1.0f,
			Vector( 0.0f, 0.0f, -1.6f ),
			Vector( 0, 0, 0 ),
			Vector( 0.418f, -0.185f, 4.192f ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
		// 14. Stun Baton (1.26x — supports two-handed riot-baton grip along shaft)
		{
			"weapon_stunstick",
			"models/vr_weapons/vr_stunstick.mdl",
			nullptr, nullptr, nullptr,
			nullptr, nullptr,
			true,  false, false, false, false, false, false, false, false, false, false, true,
			VR_POUCH_NONE, 0, 0.0f, 0.0f, 1.0f,
			Vector( 8.568f, 0.0f, 3.717f ),
			Vector( 0, 0, 0 ),
			Vector( 0, 0, 0 ),
			Vector( 0, 0, 0 ), QAngle( 0, 0, 0 )
		},
	};
}

CBaseVRWeapon::CBaseVRWeapon()
	: m_pVRConfig( nullptr )
	, m_bHasForegrip( false )
	, m_bTwoHandedActive( false )
	, m_bChambered( true )
	, m_bMagazineInserted( true )
	, m_bSlideLockedBack( false )
	, m_flSlideProgress( 0.0f )
	, m_vecVRGripOffsetPos( vec3_origin )
	, m_angVRGripOffsetAng( vec3_angle )
{
}

const VRWeaponConfig_t *CBaseVRWeapon::FindVRWeaponConfig( const char *classname )
{
	if ( !classname || !classname[0] )
		return nullptr;
	for ( const auto &cfg : kVRWeaponConfigs )
	{
		if ( !Q_stricmp( cfg.classname, classname ) )
			return &cfg;
	}
	return nullptr;
}

void CBaseVRWeapon::VRInitWeaponConfig( const char *classname )
{
	m_pVRConfig = FindVRWeaponConfig( classname );
	if ( m_pVRConfig )
	{
		m_bHasForegrip = m_pVRConfig->bHasForegrip;
		m_vecVRGripOffsetPos = m_pVRConfig->vecGripOffsetPos;
		m_angVRGripOffsetAng = m_pVRConfig->angGripOffsetAng;
	}
	else
	{
		m_bHasForegrip = false;
		m_vecVRGripOffsetPos.Init();
		m_angVRGripOffsetAng.Init();
	}
}

float CBaseVRWeapon::GetVRRecoilMultiplier() const
{
	if ( m_bTwoHandedActive && m_bHasForegrip )
		return m_pVRConfig ? m_pVRConfig->flRecoilScaleTwoHanded : VR_TWO_HAND_RECOIL_SCALE;
	return 1.0f;
}

void CBaseVRWeapon::SetVRSlideLockedBack( bool bLocked )
{
	m_bSlideLockedBack = bLocked;
	if ( bLocked )
		m_flSlideProgress = 1.0f;
}

void CBaseVRWeapon::SetVRSlideProgress( float flProgress )
{
	m_flSlideProgress = clamp( flProgress, 0.0f, 1.0f );
}

void CBaseVRWeapon::GetGlobalVRGripOffset( Vector &outPos, QAngle &outAng )
{
	outPos.Init();
	outAng.Init();
#ifdef CLIENT_DLL
	float posArr[3], angArr[3];
	ParseVec3String( vr_grip_offset_pos.GetString(), posArr );
	ParseVec3String( vr_grip_offset_ang.GetString(), angArr );
	outPos.Init( posArr[0], posArr[1], posArr[2] );
	outAng.Init( angArr[0], angArr[1], angArr[2] );
#endif
}

void CBaseVRWeapon::ComputeVRGripPose( const matrix3x4_t &handWorld, matrix3x4_t &outWeaponRoot ) const
{
	Vector globalPos;
	QAngle globalAng;
	GetGlobalVRGripOffset( globalPos, globalAng );

	const Vector totalPos = m_vecVRGripOffsetPos + globalPos;
	const QAngle totalAng = m_angVRGripOffsetAng + globalAng;
	if ( totalPos.IsZero() && totalAng.x == 0.0f && totalAng.y == 0.0f && totalAng.z == 0.0f )
	{
		MatrixCopy( handWorld, outWeaponRoot );
		return;
	}

	matrix3x4_t offsetMat;
	AngleMatrix( totalAng, totalPos, offsetMat );
	ConcatTransforms( handWorld, offsetMat, outWeaponRoot );
}
#endif
