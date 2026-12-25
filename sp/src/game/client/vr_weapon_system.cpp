#include "cbase.h"
#ifdef EZ2_VR
#include "vr_weapon_system.h"
#include "vr_hands.h"
#include "vr_base_weapon.h"
#include "vr_magazine_profiles.h"
#include "vr_shared_bridge.h"
#include "vr_manager.h"
#include "c_basehlplayer.h"
#include "hl2/basehlcombatweapon_shared.h"
#include "model_types.h"
#include "fx.h"
#include "c_te_legacytempents.h"
#include "r_efx.h"
#include "dlight.h"
#include "tier2/renderutils.h"
#include "view.h"
#include "usercmd.h"
#include "in_buttons.h"
#include "filesystem.h"
#include "tier0/memdbgon.h"

#pragma comment( linker, "/EXPORT:EZ2VR_ReadWeaponPoseV2=_EZ2VR_ReadWeaponPoseV2" )

namespace
{
	ConVar ez2vr_two_hand_aim( "ez2vr_two_hand_aim", "1", FCVAR_ARCHIVE, "Allow offhand Grip to stabilize supported tracked weapons." );
	ConVar ez2vr_left_handed( "ez2vr_left_handed", "0", FCVAR_ARCHIVE, "Hold tracked weapon models with the left controller." );
	ConVar ez2vr_wpn_scale( "ez2vr_wpn_scale", "1.0", FCVAR_ARCHIVE, "Scale tracked weapon models around the grip.", true, 0.5f, true, 2.0f );
	ConVar ez2vr_weapon_sights( "ez2vr_weapon_sights", "1", FCVAR_ARCHIVE, "Render collimated holographic reticles and tritium iron-sight dots on VR weapons." );
	ConVar ez2vr_weapon_debug( "ez2vr_weapon_debug", "0", FCVAR_CHEAT, "Draw the tracked weapon's socket and forward axes." );

	struct WeaponProfile
	{
		const char *classname;
		const char *model;
		Vector grip;
		float yaw;
		bool usesReserveModel;
	};

	const WeaponProfile kProfiles[] =
	{
#define EZ2VR_WEAPON( classname, path, x, y, z, yaw, reserve ) { #classname, path, Vector( x, y, z ), yaw, reserve },
#include "vr_weapon_models.inc"
#undef EZ2VR_WEAPON
	};

	struct ForegripProfile
	{
		const char *classname;
		Vector point;
	};

	const ForegripProfile kForegrips[] =
	{
		{ "weapon_ar2",        Vector(  0.25f,   4.0f,  0.8f ) },
		{ "weapon_ar2_proto",  Vector(  0.25f,   4.0f,  0.8f ) },
		{ "weapon_crossbow",   Vector(  2.1f,  -11.0f,  0.2f ) },
		{ "weapon_rpg",        Vector( -1.0f,   -5.0f, -1.0f ) },
		{ "weapon_shotgun",    Vector( -0.4f,    6.0f, -0.6f ) },
		{ "weapon_smg1",       Vector( -1.25f,   4.0f,  0.8f ) },
		{ "weapon_smg2",       Vector(  0.3f,    4.2f, -2.8f ) },
		{ "weapon_physcannon", Vector(  0.2f,  -10.2f,  1.4f ) },
		{ "weapon_crowbar",    Vector( -0.5f,   -1.5f,  0.0f ) },
		{ "weapon_stunstick",  Vector(  0.0f,   -1.8f,  2.5f ) },
		{ "weapon_pistol",     Vector(  0.0f,   -1.9f, -4.3f ) },
		{ "weapon_pulsepistol",Vector(  0.0f,   -1.9f, -4.6f ) },
		{ "weapon_357",        Vector(  2.4f,   -2.0f, -1.4f ) },
		{ "weapon_frag",       Vector(  0.0f,    0.0f, -2.1f ) },
		{ "weapon_hopwire",    Vector(  0.0f,    0.0f, -2.1f ) },
		{ "weapon_endgame",    Vector(  0.0f,    0.0f, -2.1f ) },
		{ "weapon_slam",       Vector( -1.0f,    1.0f, -1.6f ) },
		{ "weapon_bugbait",    Vector( -1.0f,   -1.0f, -1.6f ) },
	};
	// Weapon-specific two-handed grip ergonomics (tailored per weapon!)
	// Angles are authored for LEFT off-hand (hand == 0); yaw & roll mirror automatically for RIGHT off-hand (hand == 1).
	struct TwoHandGripProfile
	{
		const char *classname;
		bool closeGrip;          // True for cupped handgun/throwable stabilization; false for long-arm foregrip pivot
		float grabRadius;        // Off-hand Grip capture radius (Hammer units)
		float holdRadius;        // Max stretch before releasing two-hand lock
		float closeBlend;        // Close-grip quaternion slerp weight (0.0..0.5)
		float handPitch;         // Support glove local pitch relative to fitted weapon grip (deg)
		float handYaw;           // Support glove local yaw (left-hand sign; mirrored for right off-hand)
		float handRoll;          // Support glove local roll (left-hand sign; -82 = palm cupped upward under barrel)
		float sideOffset;        // Support glove inward/outward lateral Y offset (left-hand sign)
		float upOffset;          // Support glove vertical Z offset
		float fingerCurl;        // Finger curl degrees for the support hand (more negative = tighter grip)
	};

	const TwoHandGripProfile kTwoHandProfiles[] =
	{
		// Pistols & Revolver: tailored thumbs-forward / cupped support grip cleanly wrapping dominant hand
		{ "weapon_pistol",      true,  9.0f, 13.5f, 0.42f,  10.0f,  26.0f, -22.0f,  1.15f, -0.55f, -14.0f },
		{ "weapon_pulsepistol", true,  9.0f, 13.5f, 0.40f,  10.0f,  26.0f, -24.0f,  1.15f, -0.55f, -14.0f },
		{ "weapon_357",         true,  9.0f, 13.5f, 0.38f,  14.0f,  28.0f, -30.0f,  1.10f, -0.65f, -13.0f },
		// SMGs: MP7 upright vertical foregrip vs MP5SD C-clamp suppressor cradle / Core MP5K vertical foregrip
		{ "weapon_smg1",        false, 14.5f, 18.0f, 0.0f,  -6.0f,  10.0f,  -8.0f,  0.15f, -0.15f, -16.0f },
		{ "weapon_smg2",        false, 14.5f, 18.0f, 0.0f,   4.0f,  12.0f, -60.0f,  0.35f, -1.15f, -14.0f },
		// Shotgun: deep under-barrel cupped SPAS-12 pump cradle (locked to live pump_bone!)
		{ "weapon_shotgun",     false, 15.5f, 19.0f, 0.0f,   6.0f,  10.0f, -82.0f,  0.35f, -1.85f,  -9.0f },
		// Pulse Rifles: Combine under-receiver forward handguard cradle (ahead of side mag!)
		{ "weapon_ar2",         false, 15.0f, 18.5f, 0.0f,   5.0f,  12.0f, -78.0f,  0.35f, -1.55f, -10.0f },
		{ "weapon_ar2_proto",   false, 15.5f, 19.0f, 0.0f,   5.0f,  12.0f, -72.0f,  0.40f, -1.55f, -12.0f },
		// Precision & Heavy: Crossbow under-forend cradle, RPG forward launch-tube cradle, Gravity Gun chassis
		{ "weapon_crossbow",    false, 15.0f, 18.5f, 0.0f,   8.0f,  14.0f, -82.0f,  0.30f, -1.45f,  -9.0f },
		{ "weapon_rpg",         false, 16.0f, 20.0f, 0.0f,   0.0f,   8.0f, -84.0f,  0.28f, -1.65f,  -5.0f },
		{ "weapon_physcannon",  false, 14.5f, 18.0f, 0.0f,   6.0f,  10.0f, -84.0f,  0.25f, -1.45f,  -4.0f },
		// Melee: two-handed riot-baton / crowbar forward shaft grip
		{ "weapon_stunstick",   false, 13.5f, 17.0f, 0.0f, -24.0f,  10.0f, -14.0f,  0.15f, -0.10f, -18.0f },
		{ "weapon_crowbar",     false, 13.5f, 17.0f, 0.0f, -18.0f,  10.0f, -14.0f,  0.15f, -0.10f, -18.0f },
		// Throwables & Utility: gentle cupped two-hand hold
		{ "weapon_frag",        true,  8.5f, 12.5f, 0.30f,  18.0f,  24.0f, -55.0f,  0.85f, -0.45f,  -6.0f },
		{ "weapon_hopwire",     true,  8.5f, 12.5f, 0.30f,  18.0f,  24.0f, -55.0f,  0.85f, -0.45f,  -6.0f },
		{ "weapon_endgame",     true,  8.5f, 12.5f, 0.30f,  18.0f,  24.0f, -55.0f,  0.85f, -0.45f,  -6.0f },
		{ "weapon_slam",        true,  8.5f, 12.5f, 0.30f,  16.0f,  20.0f, -62.0f,  0.80f, -0.45f,  -6.0f },
		{ "weapon_bugbait",     true,  8.5f, 12.5f, 0.30f,  18.0f,  24.0f, -55.0f,  0.85f, -0.45f,  -6.0f },
	};

	const TwoHandGripProfile kDefaultTwoHandProfile =
		{ "", true, 8.5f, 13.0f, 0.35f, 12.0f, 16.0f, -24.0f, 0.55f, -0.40f, -10.0f };

	const TwoHandGripProfile &GetTwoHandProfile( const char *classname )
	{
		if ( classname && classname[0] )
		{
			for ( const TwoHandGripProfile &p : kTwoHandProfiles )
				if ( !Q_stricmp( p.classname, classname ) )
					return p;
		}
		return kDefaultTwoHandProfile;
	}

	// Per-weapon dominant-hand 5-finger curl profile (thumb, indexIdle, indexFire, middle, ring, pinky)
	// plus fallback wrist offsets for stock non-VR models (e.g. crowbar, physcannon, bugbait).
	struct DominantHandProfile
	{
		const char *classname;
		float thumb;
		float indexIdle;
		float indexFire;
		float middle;
		float ring;
		float pinky;
		float fallbackPitch;
		float fallbackRoll;
		float fallbackUp;
	};

	const DominantHandProfile kDomHandProfiles[] =
	{
		{ "weapon_pistol",      -11.0f,   7.0f, -14.0f, -16.0f, -17.0f, -18.0f,   8.0f,  0.0f, -0.8f },
		{ "weapon_pulsepistol", -10.0f,   8.0f, -14.0f, -15.0f, -16.0f, -17.0f,  10.0f,  0.0f, -1.2f },
		{ "weapon_357",          -9.0f,   8.0f, -13.0f, -14.0f, -15.0f, -16.0f,  14.0f,  0.0f, -0.4f },
		{ "weapon_smg1",        -12.0f,   6.0f, -15.0f, -16.0f, -17.0f, -18.0f,   5.0f,  0.0f, -0.9f },
		{ "weapon_smg2",        -11.0f,   6.0f, -15.0f, -16.0f, -17.0f, -18.0f,  10.0f,  0.0f, -0.9f },
		{ "weapon_shotgun",     -10.0f,   7.0f, -14.0f, -15.0f, -16.0f, -17.0f,  18.0f,  0.0f,  0.2f },
		{ "weapon_ar2",          -9.0f,   7.0f, -14.0f, -14.0f, -15.0f, -16.0f,  14.0f,  0.0f, -1.0f },
		{ "weapon_ar2_proto",    -9.0f,   7.0f, -14.0f, -14.0f, -15.0f, -16.0f,  14.0f,  0.0f, -1.0f },
		{ "weapon_crossbow",     -8.0f,   7.0f, -13.0f, -14.0f, -15.0f, -16.0f,  18.0f,  0.0f,  0.3f },
		{ "weapon_rpg",         -11.0f,   6.0f, -14.0f, -16.0f, -17.0f, -18.0f,  10.0f,  0.0f, -0.2f },
		{ "weapon_physcannon",   -8.0f,   5.0f, -13.0f, -12.0f, -13.0f, -14.0f,   8.0f,  0.0f, -0.8f },
		// Melee: full clenched baton/crowbar fist (no floating trigger finger!)
		{ "weapon_stunstick",   -14.0f, -17.0f, -19.0f, -18.0f, -19.0f, -20.0f, -18.0f,  6.0f,  0.0f },
		{ "weapon_crowbar",     -14.0f, -17.0f, -19.0f, -18.0f, -19.0f, -20.0f, -16.0f,  6.0f,  0.0f },
		// Round grenades / throwables: cupped spherical palm wrap!
		{ "weapon_frag",         -6.0f,  -7.0f,  -9.0f,  -8.0f,  -9.0f, -10.0f,  12.0f, 32.0f, -0.4f },
		{ "weapon_hopwire",      -6.0f,  -7.0f,  -9.0f,  -8.0f,  -9.0f, -10.0f,  12.0f, 32.0f, -0.4f },
		{ "weapon_endgame",      -6.0f,  -7.0f,  -9.0f,  -8.0f,  -9.0f, -10.0f,  12.0f, 32.0f, -0.4f },
		{ "weapon_bugbait",      -5.0f,  -6.0f,  -9.0f,  -7.0f,  -8.0f,  -9.0f,  12.0f, 32.0f, -0.4f },
		// Flat explosive satchel: wide palm-side hold
		{ "weapon_slam",         -4.0f,  -3.0f,  -6.0f,  -5.0f,  -6.0f,  -7.0f,  14.0f, 58.0f, -0.8f },
	};

	const DominantHandProfile kDefaultDomProfile =
		{ "", -10.0f, 6.0f, -14.0f, -15.0f, -16.5f, -17.5f, 8.0f, 0.0f, -0.6f };

	const DominantHandProfile &GetDomHandProfile( const char *classname )
	{
		if ( classname && classname[0] )
		{
			for ( const DominantHandProfile &p : kDomHandProfiles )
				if ( !Q_stricmp( p.classname, classname ) )
					return p;
		}
		return kDefaultDomProfile;
	}

	void FillDominantFingers( const char *classname, bool triggerDown, float outFingers[5] )
	{
		if ( !outFingers )
			return;
		const DominantHandProfile &dp = GetDomHandProfile( classname );
		outFingers[0] = dp.thumb;
		outFingers[1] = triggerDown ? dp.indexFire : dp.indexIdle;
		outFingers[2] = dp.middle;
		outFingers[3] = dp.ring;
		outFingers[4] = dp.pinky;
	}

	constexpr float kForegripReach = VR_FOREGRIP_GRAB_RADIUS;
	constexpr float kCloseGripThreshold = 4.0f;

	class CTrackedWeaponModel : public C_BaseAnimating
	{
	public:
		void GetRenderBounds( Vector &mins, Vector &maxs ) override
		{
			BaseClass::GetRenderBounds( mins, maxs );
			const float extent = 48.0f * GetModelScale();
			VectorMin( mins, Vector( -extent, -extent, -extent ), mins );
			VectorMax( maxs, Vector( extent, extent, extent ), maxs );
		}

	private:
		DECLARE_CLASS( CTrackedWeaponModel, C_BaseAnimating );
	};

	const unsigned kCommandHistory = 256;
	EZ2VR_WeaponPoseV2 s_commands[kCommandHistory] = {};
	CHandle<C_BaseAnimating> s_model;
	CHandle<C_BaseCombatWeapon> s_weapon;
	CRefCountedModelIndex s_dynamicModel;
	matrix3x4_t s_inverseGrip;
	matrix3x4_t s_muzzle;
	matrix3x4_t s_grip;
	matrix3x4_t s_displayGrip;
	matrix3x4_t s_world;
	Vector s_previousHand;
	Vector s_velocity( 0, 0, 0 );
	float s_previousHandTime = -1.0f;
	int s_muzzleAttachment = 0;
	int s_brassAttachment = 0;
	int s_hudAttachment = 0;
	int s_sightAttachment = 0;
	int s_sightFrontAttachment = 0;
	int s_rackAttachment = 0;
	int s_magWellAttachment = 0;
	int s_physPoseParam = -1;
	float s_physPoseValue = 0.0f;
	int s_physRackSequence = -1;
	int s_physMagBodygroup = -1;
	bool s_physModelRequested = false;
	bool s_physModel = false;
	int s_physRetryFrames = 0;
	bool s_physHasForegrip = false;
	bool s_physPumpIsForegrip = false;
	Vector s_physForegripLocal = vec3_origin;
	bool s_hasHandGripSocket = false;
	Vector s_handGripLocalPos = vec3_origin;
	QAngle s_handGripLocalAng = vec3_angle;
	bool s_hasHandForegripSocket = false;
	Vector s_handForegripOffset = vec3_origin;
	QAngle s_handForegripAng = vec3_angle;
	matrix3x4_t s_dominantHandWorld;
	int s_lastShotSerial = -1;
	int s_lastEventSerial = -1;
	float s_blowbackTimer = 0.0f;
	float s_recoilPitch = 0.0f;
	float s_recoilBack = 0.0f;
	int s_poseFrame = -1;
	bool s_warned = false;
	bool s_muzzleValid = false;
	bool s_swingLatched = true;
	CHandle<C_BaseCombatWeapon> s_supportWeapon;
	Vector s_supportAnchor;
	matrix3x4_t s_supportHandMatrix;
	float s_supportFingerCurl = -9.0f;
	int s_supportGripHand = -1;
	int s_supportPoseFrame = -1;
	bool s_supportCloseMode = false;
	Quaternion s_closeGrabRelQuat( 0, 0, 0, 1 );
	bool s_supportGripDown[2] = { true, true };

	C_BaseCombatWeapon *GetTrackedWeapon( const WeaponProfile **selectedProfile = nullptr )
	{
		if ( !g_EZ2VRManager.IsEnabled() || !engine->IsInGame() ||
			engine->IsLevelMainMenuBackground() )
			return nullptr;

		C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
		if ( !player || !player->IsAlive() || player->IsObserver() || player->GetVehicle() ||
			!player->InFirstPersonView() || render->GetViewEntity() != player->entindex() )
			return nullptr;

		C_BaseCombatWeapon *weapon = player->GetActiveWeapon();
		if ( !weapon )
			return nullptr;

		const C_BaseHLCombatWeapon *hlWeapon = dynamic_cast<C_BaseHLCombatWeapon *>( weapon );
		if ( hlWeapon && hlWeapon->IsDualWielding() )
			return nullptr;

		for ( const WeaponProfile &profile : kProfiles )
		{
			if ( Q_stricmp( weapon->GetName(), profile.classname ) )
				continue;
			if ( selectedProfile )
				*selectedProfile = &profile;
			return weapon;
		}
		return nullptr;
	}

	const Vector *ForegripPoint( const WeaponProfile &profile )
	{
		for ( const ForegripProfile &foregrip : kForegrips )
			if ( !Q_stricmp( profile.classname, foregrip.classname ) )
				return &foregrip.point;
		return nullptr;
	}

	bool ForegripOffset( const WeaponProfile &profile, float scale, Vector &offset )
	{
		if ( s_physModel )
		{
			if ( s_physHasForegrip )
			{
				VectorRotate( s_physForegripLocal * scale, s_inverseGrip, offset );
				return true;
			}
			// Universal fallback: allow close-grip two-handed stabilization on any VR weapon!
			offset = Vector( 1.0f, 0.0f, -1.5f ) * scale;
			return true;
		}
		const Vector *point = ForegripPoint( profile );
		if ( point )
		{
			VectorRotate( ( *point - profile.grip ) * scale, s_inverseGrip, offset );
			return true;
		}
		offset = Vector( 1.0f, 0.0f, -1.5f ) * scale;
		return true;
	}

	void BuildWeaponSpecificSupportMatrix( const matrix3x4_t &fittedGrip, const Vector &socketWorld,
		int offhandIndex, const TwoHandGripProfile &thp, float scale, matrix3x4_t &outSupportWorld )
	{
		const float handSign = ( offhandIndex == 0 ) ? 1.0f : -1.0f;
		matrix3x4_t localRot;
		if ( s_hasHandForegripSocket && !thp.closeGrip )
		{
			// Model-authored hand_foregrip socket: Workshop MP5SD automatically gets suppressor C-clamp,
			// Core stock MP5K automatically gets upright vertical foregrip, SPAS-12 gets under-pump cradle!
			AngleMatrix( QAngle( s_handForegripAng.x, s_handForegripAng.y * handSign, s_handForegripAng.z * handSign ), localRot );
			ConcatTransforms( fittedGrip, localRot, outSupportWorld );

			Vector fwdAx, leftAx, upAx;
			MatrixGetColumn( fittedGrip, 0, fwdAx );
			MatrixGetColumn( fittedGrip, 1, leftAx );
			MatrixGetColumn( fittedGrip, 2, upAx );
			const Vector finalPos = socketWorld
				+ fwdAx * ( s_handForegripOffset.x * scale )
				+ leftAx * ( s_handForegripOffset.y * handSign * scale )
				+ upAx * ( s_handForegripOffset.z * scale );
			MatrixSetColumn( finalPos, 3, outSupportWorld );
			return;
		}
		AngleMatrix( QAngle( thp.handPitch, thp.handYaw * handSign, thp.handRoll * handSign ), localRot );
		ConcatTransforms( fittedGrip, localRot, outSupportWorld );

		Vector rightOrLeft, upAxis;
		MatrixGetColumn( fittedGrip, 1, rightOrLeft );
		MatrixGetColumn( fittedGrip, 2, upAxis );
		const Vector finalPos = socketWorld +
			rightOrLeft * ( thp.sideOffset * handSign * scale ) +
			upAxis * ( thp.upOffset * scale );
		MatrixSetColumn( finalPos, 3, outSupportWorld );
	}

	void BuildWeaponSpecificDominantMatrix( const matrix3x4_t &displayGrip, int domHandIndex,
		const char *classname, float scale, matrix3x4_t &outDomWorld )
	{
		// Model hand_grip angles are authored for right dominant hand (1); mirror yaw/roll/Y for left-handed mode (0).
		const float domMirror = ( domHandIndex == 1 ) ? 1.0f : -1.0f;
		matrix3x4_t localHand;
		if ( s_hasHandGripSocket )
		{
			AngleMatrix(
				QAngle( s_handGripLocalAng.x, s_handGripLocalAng.y * domMirror, s_handGripLocalAng.z * domMirror ),
				Vector( s_handGripLocalPos.x * scale, s_handGripLocalPos.y * domMirror * scale, s_handGripLocalPos.z * scale ),
				localHand );
		}
		else
		{
			const DominantHandProfile &dp = GetDomHandProfile( classname );
			AngleMatrix(
				QAngle( dp.fallbackPitch, 0.0f, dp.fallbackRoll * domMirror ),
				Vector( 0.0f, 0.0f, dp.fallbackUp * scale ),
				localHand );
		}
		ConcatTransforms( displayGrip, localHand, outDomWorld );
	}

	bool FitCloseSupportGrip( const matrix3x4_t &dominant, const matrix3x4_t &offhand, const Vector &localOffset,
		const Quaternion &relQuat, int offhandIndex, const TwoHandGripProfile &thp, float scale,
		matrix3x4_t &fitted, Vector &socket, matrix3x4_t &outSupportMat, float maxRadius )
	{
		Vector pivot, offPos;
		MatrixGetColumn( dominant, 3, pivot );
		MatrixGetColumn( offhand, 3, offPos );
		if ( !pivot.IsValid() || !offPos.IsValid() )
			return false;
		Vector expected;
		VectorTransform( localOffset, dominant, expected );
		if ( offPos.DistToSqr( expected ) > Square( maxRadius ) && offPos.DistToSqr( pivot ) > Square( maxRadius ) )
			return false;

		// Smooth quaternion blend tailored per sidearm/weapon for zero-snap tremor cancellation!
		Quaternion qDom, qOff, qOffTarget, qBlended;
		MatrixQuaternion( dominant, qDom );
		MatrixQuaternion( offhand, qOff );
		QuaternionMult( qOff, relQuat, qOffTarget );
		QuaternionSlerp( qDom, qOffTarget, clamp( thp.closeBlend, 0.0f, 0.50f ), qBlended );
		QuaternionMatrix( qBlended, pivot, fitted );

		VectorTransform( localOffset, fitted, socket );
		if ( !socket.IsValid() )
			return false;
		BuildWeaponSpecificSupportMatrix( fitted, socket, offhandIndex, thp, scale, outSupportMat );
		MatrixGetColumn( outSupportMat, 3, socket );
		return socket.IsValid();
	}

	bool CanReachForegrip( const Vector &point )
	{
		C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
		if ( !player || !point.IsValid() )
			return false;
		const Vector start = player->Weapon_ShootPosition();
		if ( start.DistToSqr( point ) > Square( 72.0f ) )
			return false;
		trace_t trace;
		UTIL_TraceLine( start, point, MASK_SOLID_BRUSHONLY, player, COLLISION_GROUP_NONE, &trace );
		return !trace.DidHit();
	}

	bool FitSupportGrip( const matrix3x4_t &dominant, const Vector &support, const Vector &localOffset,
		matrix3x4_t &fitted, Vector &socket, bool allowPumpCompression = false, float pumpPullBack = 0.0f )
	{
		Vector pivot, expected;
		MatrixGetColumn( dominant, 3, pivot );
		VectorRotate( localOffset, dominant, expected );
		Vector measured = support - pivot;
		if ( !pivot.IsValid() || !expected.IsValid() || !measured.IsValid() )
			return false;
		const float expectedLength = VectorNormalize( expected );
		const float measuredLength = VectorNormalize( measured );
		const float alignment = DotProduct( expected, measured );
		const float minLen = allowPumpCompression ? MAX( 3.0f, expectedLength - 14.0f ) : MAX( 3.0f, expectedLength - ( kForegripReach + 3.5f ) );
		const float maxLen = expectedLength + kForegripReach + 4.0f;
		const float minAlign = allowPumpCompression ? 0.15f : 0.30f;
		if ( expectedLength < 2.5f || measuredLength < minLen || measuredLength > maxLen || alignment < minAlign )
			return false;

		// Align the grip-to-foregrip vector, not the barrel, to preserve the grip's vertical offset.
		Vector axis = CrossProduct( expected, measured );
		const float sine = VectorNormalize( axis );
		if ( sine > 0.0001f )
		{
			matrix3x4_t delta;
			MatrixBuildRotationAboutAxis( axis, RAD2DEG( atan2f( sine, alignment ) ), delta );
			ConcatTransforms( delta, dominant, fitted );
			MatrixSetColumn( pivot, 3, fitted );
		}
		else
			MatrixCopy( dominant, fitted );
		if ( allowPumpCompression )
		{
			// Lock the support hand directly to the live animated SPAS-12 pump bone position!
			const Vector livePumpLocal = localOffset - Vector( pumpPullBack, 0.0f, 0.0f );
			VectorTransform( livePumpLocal, fitted, socket );
		}
		else
		{
			VectorTransform( localOffset, fitted, socket );
		}
		return socket.IsValid();
	}

	void DropModel()
	{
		if ( C_BaseAnimating *model = s_model.Get() )
			model->Release();
		s_model = nullptr;
		s_weapon = nullptr;
		s_dynamicModel.Set( -1 );
		s_poseFrame = -1;
		s_sightAttachment = 0;
		s_sightFrontAttachment = 0;
		s_rackAttachment = 0;
		s_magWellAttachment = 0;
		s_physPoseParam = -1;
		s_physPoseValue = 0.0f;
		s_physRackSequence = -1;
		s_physMagBodygroup = -1;
		s_physModelRequested = s_physModel = false;
		s_physRetryFrames = 0;
		s_physHasForegrip = false;
		s_physPumpIsForegrip = false;
		s_physForegripLocal.Init();
		s_hasHandGripSocket = false;
		s_handGripLocalPos.Init();
		s_handGripLocalAng.Init();
		s_hasHandForegripSocket = false;
		s_handForegripOffset.Init();
		s_handForegripAng.Init();
		s_lastShotSerial = -1;
		s_lastEventSerial = -1;
		s_blowbackTimer = 0.0f;
		s_recoilPitch = 0.0f;
		s_recoilBack = 0.0f;
		s_warned = false;
		s_muzzleValid = false;
		s_previousHandTime = -1.0f;
		s_velocity.Init();
		s_swingLatched = true;
		s_supportWeapon = nullptr;
		s_supportPoseFrame = -1;
		s_supportCloseMode = false;
		s_closeGrabRelQuat.Init( 0, 0, 0, 1 );
	}

	void TriggerShotHapticsAndRecoil( const char *classname, bool twoHanded, float &recoilPitch, float &recoilBack,
		bool &doesBlowback, bool &isFirearm )
	{
		const int dom = EZ2VR_WeaponHand();
		const int off = 1 - dom;
		const float scale = twoHanded ? VR_TWO_HAND_RECOIL_SCALE : 1.0f;
		doesBlowback = false;
		isFirearm = true;

		float duration = 0.055f;
		float freq = 140.0f;
		float amp = 0.70f;
		float pitch = 5.5f;
		float back = 0.65f;

		if ( !Q_stricmp( classname, "weapon_shotgun" ) )
		{
			duration = 0.12f; freq = 100.0f; amp = 1.00f; pitch = 14.0f; back = 1.6f;
		}
		else if ( !Q_stricmp( classname, "weapon_357" ) )
		{
			duration = 0.10f; freq = 110.0f; amp = 0.95f; pitch = 15.0f; back = 1.3f;
		}
		else if ( !Q_stricmp( classname, "weapon_rpg" ) )
		{
			duration = 0.16f; freq = 85.0f; amp = 1.00f; pitch = 9.0f; back = 1.8f;
		}
		else if ( !Q_stricmp( classname, "weapon_ar2_proto" ) )
		{
			duration = 0.07f; freq = 130.0f; amp = 0.85f; pitch = 7.5f; back = 0.9f; doesBlowback = true;
		}
		else if ( !Q_stricmp( classname, "weapon_ar2" ) )
		{
			duration = 0.06f; freq = 135.0f; amp = 0.75f; pitch = 6.0f; back = 0.75f; doesBlowback = true;
		}
		else if ( !Q_stricmp( classname, "weapon_smg1" ) || !Q_stricmp( classname, "weapon_smg2" ) )
		{
			duration = 0.045f; freq = 160.0f; amp = 0.60f; pitch = 4.5f; back = 0.55f; doesBlowback = true;
		}
		else if ( !Q_stricmp( classname, "weapon_pulsepistol" ) )
		{
			duration = 0.075f; freq = 165.0f; amp = 0.80f; pitch = 7.0f; back = 0.75f; doesBlowback = true;
		}
		else if ( !Q_stricmp( classname, "weapon_pistol" ) )
		{
			duration = 0.05f; freq = 150.0f; amp = 0.65f; pitch = 6.0f; back = 0.60f; doesBlowback = true;
		}
		else if ( !Q_stricmp( classname, "weapon_crossbow" ) )
		{
			duration = 0.08f; freq = 115.0f; amp = 0.80f; pitch = 5.0f; back = 0.85f; isFirearm = false;
		}
		else if ( !Q_stricmp( classname, "weapon_stunstick" ) || !Q_stricmp( classname, "weapon_crowbar" ) )
		{
			duration = 0.09f; freq = 130.0f; amp = 0.90f; pitch = 0.0f; back = 0.0f; isFirearm = false;
		}
		else
		{
			// Grenades / SLAM throw or plant feedback
			duration = 0.06f; freq = 140.0f; amp = 0.65f; pitch = 0.0f; back = 0.0f; isFirearm = false;
		}

		recoilPitch = clamp( recoilPitch + pitch * scale, 0.0f, 22.0f * scale );
		recoilBack = clamp( recoilBack + back * scale, 0.0f, 2.5f * scale );
		g_EZ2VRManager.TriggerHaptic( dom, duration, freq, amp );
		if ( twoHanded )
			g_EZ2VRManager.TriggerHaptic( off, duration * 0.85f, freq, amp * 0.55f );
	}

	void HandleWeaponEventFeedback( EZ2VR_WeaponEvent_t eventKind, C_BaseAnimating *model,
		const matrix3x4_t &muzzleMat, int weaponEntIndex )
	{
		const int dom = EZ2VR_WeaponHand();
		const int off = 1 - dom;
		switch ( eventKind )
		{
		case EZ2VR_EVENT_PULSE_RECHARGE:
		{
			Vector sparkPos, sparkDir;
			QAngle sparkAng;
			if ( model && s_rackAttachment > 0 && model->GetAttachment( s_rackAttachment, sparkPos, sparkAng ) && sparkPos.IsValid() )
				AngleVectors( sparkAng, &sparkDir );
			else
			{
				MatrixGetColumn( muzzleMat, 3, sparkPos );
				MatrixGetColumn( muzzleMat, 0, sparkDir );
			}
			for ( int k = 0; k < 3; ++k )
			{
				Vector dir = sparkDir + Vector( RandomFloat( -0.6f, 0.6f ), RandomFloat( -0.6f, 0.6f ), RandomFloat( 0.2f, 0.9f ) );
				VectorNormalize( dir );
				FX_ElectricSpark( sparkPos, 3, 2, &dir );
			}
			Vector muzzlePos;
			MatrixGetColumn( muzzleMat, 3, muzzlePos );
			if ( muzzlePos.IsValid() )
				FX_ElectricSpark( muzzlePos, 2, 1, &sparkDir );

			dlight_t *arcLight = effects->CL_AllocDlight( LIGHT_INDEX_MUZZLEFLASH + weaponEntIndex );
			arcLight->origin = sparkPos;
			arcLight->radius = 72.0f;
			arcLight->die = gpGlobals->curtime + 0.18f;
			arcLight->decay = arcLight->radius / 0.18f;
			arcLight->color.r = 80;
			arcLight->color.g = 215;
			arcLight->color.b = 255;
			arcLight->color.exponent = 3;

			g_EZ2VRManager.TriggerHaptic( dom, 0.14f, 180.0f, 0.95f );
			g_EZ2VRManager.TriggerHaptic( off, 0.14f, 180.0f, 0.95f );
			break;
		}
		case EZ2VR_EVENT_MAG_INSERT:
			g_EZ2VRManager.TriggerHaptic( dom, 0.05f, 125.0f, 0.65f );
			g_EZ2VRManager.TriggerHaptic( off, 0.05f, 125.0f, 0.55f );
			break;
		case EZ2VR_EVENT_MAG_EJECT:
			g_EZ2VRManager.TriggerHaptic( dom, 0.035f, 100.0f, 0.45f );
			break;
		case EZ2VR_EVENT_RACK_CHAMBER:
			g_EZ2VRManager.TriggerHaptic( dom, 0.06f, 150.0f, 0.70f );
			g_EZ2VRManager.TriggerHaptic( off, 0.055f, 150.0f, 0.65f );
			break;
		case EZ2VR_EVENT_HK_SLAP:
			g_EZ2VRManager.TriggerHaptic( dom, 0.07f, 160.0f, 0.85f );
			g_EZ2VRManager.TriggerHaptic( off, 0.08f, 160.0f, 0.95f );
			break;
		case EZ2VR_EVENT_PIN_PULL:
			g_EZ2VRManager.TriggerHaptic( dom, 0.06f, 140.0f, 0.70f );
			g_EZ2VRManager.TriggerHaptic( off, 0.06f, 140.0f, 0.80f );
			break;
		case EZ2VR_EVENT_CYLINDER_SNAP:
			g_EZ2VRManager.TriggerHaptic( dom, 0.05f, 160.0f, 0.75f );
			break;
		default:
			break;
		}
	}

	void DrawSocketAxes( const matrix3x4_t &socket, float length )
	{
		const Color colors[] = { Color( 255, 0, 0, 255 ), Color( 0, 255, 0, 255 ), Color( 0, 96, 255, 255 ) };
		Vector origin;
		MatrixGetColumn( socket, 3, origin );
		for ( int i = 0; i < 3; ++i )
		{
			Vector axis;
			MatrixGetColumn( socket, i, axis );
			RenderLine( origin, origin + axis * length, colors[i], true );
		}
	}

	bool Clip2DLineToRect( float &u0, float &v0, float &u1, float &v1, float halfW, float halfH )
	{
		const float du = u1 - u0;
		const float dv = v1 - v0;
		float t0 = 0.0f;
		float t1 = 1.0f;
		const float p[4] = { -du, du, -dv, dv };
		const float q[4] = { u0 + halfW, halfW - u0, v0 + halfH, halfH - v0 };
		for ( int i = 0; i < 4; ++i )
		{
			if ( fabsf( p[i] ) < 1e-6f )
			{
				if ( q[i] < 0.0f )
					return false;
			}
			else
			{
				const float r = q[i] / p[i];
				if ( p[i] < 0.0f )
				{
					if ( r > t1 )
						return false;
					if ( r > t0 )
						t0 = r;
				}
				else
				{
					if ( r < t0 )
						return false;
					if ( r < t1 )
						t1 = r;
				}
			}
		}
		const float nu0 = u0 + t0 * du;
		const float nv0 = v0 + t0 * dv;
		const float nu1 = u0 + t1 * du;
		const float nv1 = v0 + t1 * dv;
		u0 = nu0;
		v0 = nv0;
		u1 = nu1;
		v1 = nv1;
		return true;
	}

	bool Clip2DLineToCircle( float &u0, float &v0, float &u1, float &v1, float radius )
	{
		const float du = u1 - u0;
		const float dv = v1 - v0;
		const float a = du * du + dv * dv;
		const float r2 = radius * radius;
		if ( a < 1e-8f )
			return ( u0 * u0 + v0 * v0 ) <= r2;
		const float b = 2.0f * ( u0 * du + v0 * dv );
		const float c = u0 * u0 + v0 * v0 - r2;
		const float disc = b * b - 4.0f * a * c;
		if ( disc < 0.0f )
			return false;
		const float sq = sqrtf( disc );
		const float inv2a = 0.5f / a;
		float t0 = ( -b - sq ) * inv2a;
		float t1 = ( -b + sq ) * inv2a;
		if ( t1 < 0.0f || t0 > 1.0f )
			return false;
		t0 = MAX( 0.0f, t0 );
		t1 = MIN( 1.0f, t1 );
		if ( t0 > t1 )
			return false;
		const float nu0 = u0 + t0 * du;
		const float nv0 = v0 + t0 * dv;
		const float nu1 = u0 + t1 * du;
		const float nv1 = v0 + t1 * dv;
		u0 = nu0;
		v0 = nv0;
		u1 = nu1;
		v1 = nv1;
		return true;
	}

	void DrawSightStroke( const Vector &planeCenter, const Vector &leftAxis, const Vector &upAxis,
		float halfW, float halfH, bool circular, float u0, float v0, float u1, float v1, const Color &color )
	{
		if ( circular )
		{
			if ( !Clip2DLineToCircle( u0, v0, u1, v1, MIN( halfW, halfH ) ) )
				return;
		}
		else if ( !Clip2DLineToRect( u0, v0, u1, v1, halfW, halfH ) )
		{
			return;
		}
		const Vector p0 = planeCenter + leftAxis * u0 + upAxis * v0;
		const Vector p1 = planeCenter + leftAxis * u1 + upAxis * v1;
		RenderLine( p0, p1, color, true );
	}

	void DrawSightDot( const Vector &planeCenter, const Vector &leftAxis, const Vector &upAxis,
		float halfW, float halfH, bool circular, float u, float v, float radius, const Color &outerColor, const Color &coreColor )
	{
		const float d = radius * 0.72f;
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u - radius, v, u + radius, v, outerColor );
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u, v - radius, u, v + radius, outerColor );
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u - d, v - d, u + d, v + d, outerColor );
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u - d, v + d, u + d, v - d, outerColor );
		const float c = radius * 0.48f;
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u - c, v, u + c, v, coreColor );
		DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular, u, v - c, u, v + c, coreColor );
	}

	void DrawSightCircle( const Vector &planeCenter, const Vector &leftAxis, const Vector &upAxis,
		float halfW, float halfH, bool circular, float u, float v, float radius, int segments, const Color &color )
	{
		if ( segments < 6 || radius <= 0.0f )
			return;
		const float step = ( 2.0f * M_PI_F ) / static_cast<float>( segments );
		for ( int i = 0; i < segments; ++i )
		{
			const float a0 = step * static_cast<float>( i );
			const float a1 = step * static_cast<float>( i + 1 );
			DrawSightStroke( planeCenter, leftAxis, upAxis, halfW, halfH, circular,
				u + cosf( a0 ) * radius, v + sinf( a0 ) * radius,
				u + cosf( a1 ) * radius, v + sinf( a1 ) * radius, color );
		}
	}

	void DrawTritiumDotWorld( const Vector &center, const Vector &leftAxis, const Vector &upAxis,
		float radius, const Color &outerColor, const Color &coreColor )
	{
		const float d = radius * 0.72f;
		const float c = radius * 0.45f;
		RenderLine( center - leftAxis * radius, center + leftAxis * radius, outerColor, true );
		RenderLine( center - upAxis * radius, center + upAxis * radius, outerColor, true );
		RenderLine( center - leftAxis * d - upAxis * d, center + leftAxis * d + upAxis * d, outerColor, true );
		RenderLine( center - leftAxis * d + upAxis * d, center + leftAxis * d - upAxis * d, outerColor, true );
		RenderLine( center - leftAxis * c, center + leftAxis * c, coreColor, true );
		RenderLine( center - upAxis * c, center + upAxis * c, coreColor, true );
	}

	void DrawWeaponSights( const char *classname, C_BaseAnimating *model, float scale )
	{
		if ( !ez2vr_weapon_sights.GetBool() || !classname || !model || !s_physModel || s_sightAttachment <= 0 )
			return;

		matrix3x4_t sightMat;
		if ( !model->GetAttachment( s_sightAttachment, sightMat ) )
			return;

		Vector S, fwd, left, up;
		MatrixGetColumn( sightMat, 3, S );
		MatrixGetColumn( sightMat, 0, fwd );
		MatrixGetColumn( sightMat, 1, left );
		MatrixGetColumn( sightMat, 2, up );
		if ( !S.IsValid() || VectorNormalize( fwd ) < 0.01f || VectorNormalize( left ) < 0.01f || VectorNormalize( up ) < 0.01f )
			return;

		const Vector eyePos = CurrentViewOrigin();
		if ( !eyePos.IsValid() )
			return;

		// Case 1: 3-dot tritium iron sights (USP Match Novak combat sights & Colt Python micrometer target sights)
		if ( s_sightFrontAttachment > 0 )
		{
			matrix3x4_t frontMat;
			if ( !model->GetAttachment( s_sightFrontAttachment, frontMat ) )
				return;
			Vector frontPos;
			MatrixGetColumn( frontMat, 3, frontPos );
			if ( !frontPos.IsValid() )
				return;

			const float eyeDistSqr = eyePos.DistToSqr( S );
			if ( eyeDistSqr > Square( 48.0f ) || DotProduct( S - eyePos, fwd ) < 1.0f )
				return;

			const bool is357 = !Q_stricmp( classname, "weapon_357" );
			const bool isPulse = !Q_stricmp( classname, "weapon_pulsepistol" );
			const float earHalf = ( isPulse ? 0.33f : ( is357 ? 0.461f : 0.435f ) ) * scale;
			const Vector rearFace = S - fwd * ( ( isPulse ? 0.04f : ( is357 ? 0.18f : 0.21f ) ) * scale );
			const Vector frontFace = frontPos - fwd * ( ( isPulse ? 0.04f : ( is357 ? 0.18f : 0.30f ) ) * scale );
			const Color rearOuter( 255, 62, 48, 255 );
			const Color rearCore( 255, 232, 224, 255 );
			const Color frontOuter = isPulse ? Color( 64, 218, 255, 255 )
				: ( is357 ? Color( 255, 86, 26, 255 ) : Color( 255, 28, 24, 255 ) );
			const Color frontCore( 248, 252, 255, 255 );
			const float rearRad = ( isPulse ? 0.068f : 0.075f ) * scale;
			const float frontRad = ( isPulse ? 0.088f : 0.095f ) * scale;
			DrawTritiumDotWorld( rearFace + left * earHalf, left, up, rearRad, rearOuter, rearCore );
			DrawTritiumDotWorld( rearFace - left * earHalf, left, up, rearRad, rearOuter, rearCore );
			DrawTritiumDotWorld( frontFace, left, up, frontRad, frontOuter, frontCore );
			return;
		}

		// Case 2: Parallax-free collimated holographic/scope sight per stereo eye!
		const float eyeBehind = DotProduct( S - eyePos, fwd );
		if ( eyeBehind < 1.2f || eyeBehind > 44.0f )
			return;

		// Zero collimated optical axis to the barrel at 720 Hammer units (~15m) so shots land dead-on the reticle.
		Vector aimOrigin = S;
		if ( s_muzzleValid )
		{
			Vector muzzlePos;
			MatrixGetColumn( s_muzzle, 3, muzzlePos );
			if ( muzzlePos.IsValid() )
				aimOrigin = muzzlePos;
		}
		const Vector targetPos = aimOrigin + fwd * 720.0f;
		const float denom = DotProduct( targetPos - eyePos, fwd );
		if ( denom <= 1.0f )
			return;

		const float t = eyeBehind / denom;
		const Vector hit = eyePos + ( targetPos - eyePos ) * t;
		const float u0 = DotProduct( hit - S, left );
		const float v0 = DotProduct( hit - S, up );

		// Per-weapon physical lens aperture & bespoke reticle style
		enum SightReticleStyle { RET_MICRO, RET_EOTECH, RET_AIMPOINT, RET_SHOTGUN, RET_COMBINE, RET_PROTO, RET_CROSSBOW, RET_RPG };
		SightReticleStyle style = RET_COMBINE;
		float halfW = 1.00f * scale;
		float halfH = 0.80f * scale;
		bool circular = false;
		Color redOuter( 255, 34, 28, 255 );
		Color redCore( 255, 210, 198, 255 );

		if ( !Q_stricmp( classname, "weapon_pulsepistol" ) )
		{
			style = RET_MICRO;
			halfW = 0.72f * scale;
			halfH = 0.48f * scale;
		}
		else if ( !Q_stricmp( classname, "weapon_smg1" ) )
		{
			style = RET_EOTECH;
			halfW = 0.66f * scale;
			halfH = 0.55f * scale;
		}
		else if ( !Q_stricmp( classname, "weapon_smg2" ) )
		{
			style = RET_AIMPOINT;
			halfW = 0.54f * scale;
			halfH = 0.54f * scale;
			circular = true;
		}
		else if ( !Q_stricmp( classname, "weapon_shotgun" ) )
		{
			style = RET_SHOTGUN;
			halfW = 1.24f * scale;
			halfH = 0.88f * scale;
		}
		else if ( !Q_stricmp( classname, "weapon_ar2_proto" ) )
		{
			style = RET_PROTO;
			halfW = 1.18f * scale;
			halfH = 0.92f * scale;
			redOuter = Color( 255, 92, 32, 255 );
			redCore = Color( 255, 232, 188, 255 );
		}
		else if ( !Q_stricmp( classname, "weapon_ar2" ) )
		{
			style = RET_COMBINE;
			halfW = 1.20f * scale;
			halfH = 0.90f * scale;
		}
		else if ( !Q_stricmp( classname, "weapon_crossbow" ) )
		{
			// Inside the hollowed-out real Crossbow sniper scope bore!
			style = RET_CROSSBOW;
			halfW = 0.56f * scale;
			halfH = 0.56f * scale;
			circular = true;
		}
		else if ( !Q_stricmp( classname, "weapon_rpg" ) )
		{
			style = RET_RPG;
			halfW = 0.96f * scale;
			halfH = 1.12f * scale;
		}

		const float margin = 0.55f * scale;
		if ( fabsf( u0 ) > halfW + margin || fabsf( v0 ) > halfH + margin )
			return;

		const Vector planeCenter = S - fwd * ( 0.04f * scale );

		switch ( style )
		{
		case RET_MICRO:
		{
			// Open-top Gauss Pistol Combine micro-emitter: crisp center dot + fine angled V-wings
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.052f * scale, redOuter, redCore );
			const float g = 0.14f * scale;
			const float b = 0.30f * scale;
			const float rise = 0.08f * scale;
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - b, v0 + rise, u0 - g, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + b, v0 + rise, u0 + g, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - b * 0.85f, u0, v0 - g, redOuter );
			break;
		}
		case RET_EOTECH:
		{
			// EOTech 65-MOA circle + 4 cardinal ticks + 1-MOA dot
			const float r = 0.22f * scale;
			const float tIn = r * 0.72f;
			const float tOut = r * 1.24f;
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, r, 20, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - tOut, v0, u0 - tIn, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + tIn, v0, u0 + tOut, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - tOut, u0, v0 - tIn, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 + tIn, u0, v0 + tOut, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.042f * scale, redOuter, redCore );
			break;
		}
		case RET_AIMPOINT:
		{
			// Classic Aimpoint CompM2 circular crimson dot
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.12f * scale, 16, Color( 255, 36, 32, 160 ) );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.055f * scale, redOuter, redCore );
			break;
		}
		case RET_SHOTGUN:
		{
			// Wide SPAS-12 buckshot pattern circle + 4 bold ticks + hot center bead
			const float r = 0.38f * scale;
			const float tIn = r * 0.78f;
			const float tOut = r * 1.28f;
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, r, 24, redOuter );
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, r * 0.96f, 24, redCore );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - tOut, v0, u0 - tIn, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + tIn, v0, u0 + tOut, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - tOut, u0, v0 - tIn, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 + tIn, u0, v0 + tOut, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.055f * scale, redOuter, redCore );
			break;
		}
		case RET_COMBINE:
		{
			// Combine Overwatch angular chevron + hexagonal angled wing brackets
			const float cw = 0.18f * scale;
			const float ch = 0.16f * scale;
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - cw, v0 - ch, u0, v0 + 0.02f * scale, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + cw, v0 - ch, u0, v0 + 0.02f * scale, redOuter );
			const float bx1 = 0.34f * scale;
			const float bx2 = 0.44f * scale;
			const float by = 0.24f * scale;
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - bx1, v0 + by, u0 - bx2, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - bx2, v0, u0 - bx1, v0 - by, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + bx1, v0 + by, u0 + bx2, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + bx2, v0, u0 + bx1, v0 - by, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.050f * scale, redOuter, redCore );
			break;
		}
		case RET_PROTO:
		{
			// Prototype AR2 industrial diamond rangefinder + twin horizontal target gates + lower tick ladder
			const float dm = 0.22f * scale;
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 + dm, u0 + dm, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + dm, v0, u0, v0 - dm, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - dm, u0 - dm, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - dm, v0, u0, v0 + dm, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.56f * scale, v0, u0 - dm * 1.15f, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + dm * 1.15f, v0, u0 + 0.56f * scale, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.14f * scale, v0 - 0.38f * scale, u0 + 0.14f * scale, v0 - 0.38f * scale, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.052f * scale, redOuter, redCore );
			break;
		}
		case RET_CROSSBOW:
		{
			// Full circular sniper scope reticle inside the Crossbow's hollowed-out real scope!
			const float span = 0.54f * scale;
			const float gap = 0.08f * scale;
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - span, v0, u0 - gap, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + gap, v0, u0 + span, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 + gap, u0, v0 + span, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - span, u0, v0 - gap, redOuter );
			// Subtle outer ring & 3 ballistic bolt-drop stadia ticks below center
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.50f * scale, 24, Color( 255, 36, 28, 130 ) );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.14f * scale, v0 - 0.16f * scale, u0 + 0.14f * scale, v0 - 0.16f * scale, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.10f * scale, v0 - 0.29f * scale, u0 + 0.10f * scale, v0 - 0.29f * scale, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.06f * scale, v0 - 0.41f * scale, u0 + 0.06f * scale, v0 - 0.41f * scale, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.036f * scale, redOuter, redCore );
			break;
		}
		case RET_RPG:
		{
			// RPG flip-up ladder reticle: central launch ring + vertical elevation post + range crossbars
			const float r = 0.24f * scale;
			const float arm = 0.52f * scale;
			DrawSightCircle( planeCenter, left, up, halfW, halfH, circular, u0, v0, r, 20, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - arm, v0, u0 - r * 0.65f, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 + r * 0.65f, v0, u0 + arm, v0, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0, v0 - 0.65f * scale, u0, v0 + 0.45f * scale, redOuter );
			DrawSightStroke( planeCenter, left, up, halfW, halfH, circular, u0 - 0.22f * scale, v0 - 0.42f * scale, u0 + 0.22f * scale, v0 - 0.42f * scale, redOuter );
			DrawSightDot( planeCenter, left, up, halfW, halfH, circular, u0, v0, 0.052f * scale, redOuter, redCore );
			break;
		}
		}
	}
}

extern "C" int __cdecl EZ2VR_ReadWeaponPoseV2( int32_t commandNumber, uint32_t outputSize, EZ2VR_WeaponPoseV2 *output )
{
	if ( commandNumber <= 0 || !output || outputSize != sizeof( *output ) )
		return 0;

	const EZ2VR_WeaponPoseV2 &entry = s_commands[static_cast<unsigned>( commandNumber ) % kCommandHistory];
	if ( entry.commandNumber != commandNumber )
		return 0;

	*output = entry;
	return 1;
}

int EZ2VR_WeaponHand()
{
	return ez2vr_left_handed.GetBool() ? 0 : 1;
}

bool EZ2VR_PhysicalMagazineRequested( const char *classname )
{
	if ( !g_EZ2VRManager.IsEnabled() )
		return false;
	return !classname || EZ2VR_FindMagazineProfile( classname ) != nullptr;
}

bool EZ2VR_CanSelectEmptyMagazineWeapon( const C_BaseCombatWeapon *weapon )
{
	if ( !g_EZ2VRManager.IsEnabled() || !weapon || !EZ2VR_PhysicalMagazineRequested( weapon->GetName() ) )
		return false;
	const auto *hlWeapon = dynamic_cast<const C_BaseHLCombatWeapon *>( weapon );
	const auto *localPlayer = C_BasePlayer::GetLocalPlayer();
	return localPlayer && weapon->GetOwner() == localPlayer && hlWeapon && !hlWeapon->IsDualWielding();
}

void EZ2VR_UpdateTrackedWeapon( const matrix3x4_t *hand )
{
	s_poseFrame = -1;
	s_muzzleValid = false;
	s_supportPoseFrame = -1;
	const WeaponProfile *profile = nullptr;
	C_BaseCombatWeapon *weapon = GetTrackedWeapon( &profile );
	const VRWeaponConfig_t *vrCfg = profile ? CBaseVRWeapon::FindVRWeaponConfig( profile->classname ) : nullptr;
	const EZ2VR_MagazineProfile *magProfile = profile && EZ2VR_PhysicalMagazineRequested( profile->classname )
		? EZ2VR_FindMagazineProfile( profile->classname ) : nullptr;
	const char *vrModelPath = ( vrCfg && vrCfg->vrModel ) ? vrCfg->vrModel
		: ( ( magProfile && magProfile->physModel ) ? magProfile->physModel : nullptr );
	const bool physRequested = vrModelPath != nullptr;
	if ( s_weapon.Get() != weapon || s_physModelRequested != physRequested )
	{
		DropModel();
		s_weapon = weapon;
		s_physModelRequested = physRequested;
		s_physModel = physRequested && filesystem->FileExists( vrModelPath, "GAME" );
		if ( physRequested && !s_physModel )
			Warning( "[EZ2VR] Physical weapon model '%s' is missing; using the stock rigid model.\n", vrModelPath );
	}
	if ( !weapon || !hand )
	{
		s_supportWeapon = nullptr;
		s_lastShotSerial = -1;
		s_lastEventSerial = -1;
		s_previousHandTime = -1.0f;
		s_velocity.Init();
		return;
	}

	if ( !weapon->GetVRConfig() )
		weapon->VRInitWeaponConfig( profile->classname );

	const bool pistol = !Q_stricmp( profile->classname, "weapon_pistol" );
	const bool pulse = !Q_stricmp( profile->classname, "weapon_pulsepistol" );
	const int ammoType = weapon->GetPrimaryAmmoType();
	if ( profile->usesReserveModel && ammoType >= 0 &&
		C_BasePlayer::GetLocalPlayer()->GetAmmoCount( ammoType ) <= 0 )
		return;

	C_BaseAnimating *model = s_model.Get();
	if ( !model )
	{
		if ( s_warned )
			return;

		const char *modelPath = s_physModel ? vrModelPath : profile->model;
		int index = modelinfo->GetModelIndex( modelPath );
		if ( index == -1 )
		{
			if ( s_dynamicModel.Get() == -1 )
				s_dynamicModel.Set( modelinfo->RegisterDynamicModel( modelPath, true ) );
			index = s_dynamicModel.Get();
		}
		if ( IsDynamicModelIndex( index ) && modelinfo->IsDynamicModelLoading( index ) )
			return;

		MDLCACHE_CRITICAL_SECTION();
		model = new CTrackedWeaponModel;
		if ( index == -1 || !model->InitializeAsClientEntityByIndex( index, RENDER_GROUP_OTHER ) )
		{
			model->Release();
			if ( s_physModel && ++s_physRetryFrames < 180 )
			{
				// Dynamic model may still be streaming into MDLCache; retry next frame before falling back!
				return;
			}
			Warning( "[EZ2VR] Could not load tracked model '%s' for %s.\n", modelPath, profile->classname );
			if ( s_physModel )
			{
				s_physModel = false;
				s_physRetryFrames = 0;
				s_dynamicModel.Set( -1 );
				return;
			}
			s_warned = true;
			return;
		}

		// Always establish a deterministic identity entity transform & scale before sampling local sockets!
		model->SetAbsOrigin( vec3_origin );
		model->SetAbsAngles( vec3_angle );
		model->SetModelScale( 1.0f );
		model->AddEffects( EF_NODRAW );
		model->DontRecordInTools();
		model->SetSequence( 0 );
		model->SetPlaybackRate( 0.0f );
		model->SetCycle( 0.0f );
		s_muzzleAttachment = model->LookupAttachment( "muzzle" );
		if ( s_muzzleAttachment <= 0 )
			s_muzzleAttachment = model->LookupAttachment( "muzzle_attach" );
		if ( !Q_stricmp( profile->classname, "weapon_physcannon" ) )
			s_muzzleAttachment = model->LookupAttachment( "core" );
		s_brassAttachment = s_physModel ? model->LookupAttachment( "brass" ) : ( pistol ? model->LookupAttachment( "1" ) : 0 );
		s_hudAttachment = model->LookupAttachment( "hud" );
		s_sightAttachment = s_physModel ? model->LookupAttachment( "sight" ) : 0;
		s_sightFrontAttachment = s_physModel ? model->LookupAttachment( "sight_front" ) : 0;
		matrix3x4_t grip;
		if ( s_physModel )
		{
			C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
			CStudioHdr *pHdr = model->GetModelPtr();
			if ( !pHdr || model->IsDynamicModelLoading() )
			{
				model->Release();
				if ( ++s_physRetryFrames < 180 )
					return;
				Warning( "[EZ2VR] Physical weapon model '%s' studio header timed out; using stock model.\n", modelPath );
				s_physModel = false;
				s_physRetryFrames = 0;
				s_dynamicModel.Set( -1 );
				return;
			}

			s_rackAttachment = model->LookupAttachment( "slide_grab" );
			if ( s_rackAttachment <= 0 )
				s_rackAttachment = model->LookupAttachment( "rack" );
			s_magWellAttachment = model->LookupAttachment( "mag_well" );

			s_physPoseParam = -1;
			s_physPoseValue = 0.0f;
			if ( vrCfg && vrCfg->poseParamName && vrCfg->poseParamName[0] )
			{
				const int idx = model->LookupPoseParameter( pHdr, vrCfg->poseParamName );
				if ( idx >= 0 && idx < pHdr->GetNumPoseParameters() &&
					!Q_stricmp( pHdr->pPoseParameter( idx ).pszName(), vrCfg->poseParamName ) )
					s_physPoseParam = idx;
			}
			s_physRackSequence = ( s_physPoseParam < 0 ) ? model->LookupSequence( "rack" ) : -1;
			const char *bgName = ( vrCfg && vrCfg->bodygroupName ) ? vrCfg->bodygroupName : "mag";
			s_physMagBodygroup = model->FindBodygroupByName( bgName );
			const int gripAttachment = model->LookupAttachment( "grip" );
			if ( s_physRackSequence >= 0 )
			{
				model->SetSequence( s_physRackSequence );
				model->SetPlaybackRate( 0.0f );
				model->SetCycle( 0.0f );
			}
			else if ( s_physPoseParam >= 0 )
			{
				model->SetPoseParameter( pHdr, s_physPoseParam, 0.0f );
			}
			model->InvalidateBoneCache();
			const bool bonesReady = model->SetupBones( nullptr, -1, BONE_USED_BY_ATTACHMENT, gpGlobals->curtime );

			Vector gripOrigin;
			QAngle gripAngles;
			const bool gripValid = bonesReady && gripAttachment > 0 &&
				model->GetAttachmentLocal( gripAttachment, gripOrigin, gripAngles ) &&
				gripOrigin.IsValid() && gripAngles.IsValid() &&
				gripOrigin.LengthSqr() <= Square( 36.0f );
			if ( s_muzzleAttachment <= 0 || s_hudAttachment <= 0 || !gripValid )
			{
				model->Release();
				s_rackAttachment = 0;
				s_magWellAttachment = 0;
				s_physPoseParam = -1;
				s_physRackSequence = -1;
				s_physMagBodygroup = -1;
				if ( ++s_physRetryFrames < 180 )
					return;
				Warning( "[EZ2VR] Physical weapon model '%s' lacks required sockets; using the stock rigid model.\n", modelPath );
				s_physModel = false;
				s_physRetryFrames = 0;
				s_dynamicModel.Set( -1 );
				return;
			}
			s_physRetryFrames = 0;
			AngleMatrix( gripAngles, gripOrigin, grip );
			int foregripAttachment = model->LookupAttachment( "foregrip_attach" );
			if ( foregripAttachment <= 0 )
				foregripAttachment = model->LookupAttachment( "foregrip" );
			Vector fgOrigin;
			QAngle fgAngles;
			s_physPumpIsForegrip = vrCfg && vrCfg->bPumpIsForegrip;
			if ( foregripAttachment > 0 && model->GetAttachmentLocal( foregripAttachment, fgOrigin, fgAngles ) && fgOrigin.IsValid() )
			{
				s_physHasForegrip = true;
				s_physForegripLocal = fgOrigin - gripOrigin;
			}
			else if ( vrCfg && vrCfg->bHasForegrip )
			{
				s_physHasForegrip = true;
				s_physForegripLocal = vrCfg->vecForegripLocal - gripOrigin;
				fgOrigin = vrCfg->vecForegripLocal;
			}

			// Sample model-authored 6DoF dominant hand_grip and support hand_foregrip sockets
			// (works automatically and distinctly for BOTH core stock models and third-party workshop models!)
			s_hasHandGripSocket = false;
			const int handGripAtt = model->LookupAttachment( "hand_grip" );
			Vector hgOrigin;
			QAngle hgAngles;
			if ( handGripAtt > 0 && model->GetAttachmentLocal( handGripAtt, hgOrigin, hgAngles ) &&
				hgOrigin.IsValid() && hgAngles.IsValid() )
			{
				s_hasHandGripSocket = true;
				s_handGripLocalPos = hgOrigin - gripOrigin;
				s_handGripLocalAng = hgAngles;
			}

			s_hasHandForegripSocket = false;
			const int handFgAtt = model->LookupAttachment( "hand_foregrip" );
			Vector hfgOrigin;
			QAngle hfgAngles;
			if ( handFgAtt > 0 && s_physHasForegrip &&
				model->GetAttachmentLocal( handFgAtt, hfgOrigin, hfgAngles ) &&
				hfgOrigin.IsValid() && hfgAngles.IsValid() )
			{
				s_hasHandForegripSocket = true;
				s_handForegripOffset = hfgOrigin - fgOrigin;
				s_handForegripAng = hfgAngles;
			}
		}
		else
			AngleMatrix( QAngle( 0, profile->yaw, 0 ), profile->grip, grip );
		if ( pistol && ( s_muzzleAttachment <= 0 || s_brassAttachment <= 0 ) )
			Warning( "[EZ2VR] Pistol model '%s' lacks its expected muzzle or brass attachment.\n", profile->model );

		MatrixInvert( grip, s_inverseGrip );
		s_model = model;
		s_weapon = weapon;
	}

	const float dt = clamp( gpGlobals->frametime, 0.0f, 0.1f );
	s_blowbackTimer = MAX( 0.0f, s_blowbackTimer - dt );
	s_recoilPitch = Approach( 0.0f, s_recoilPitch, 65.0f * dt );
	s_recoilBack = Approach( 0.0f, s_recoilBack, 12.0f * dt );

	// Scale stock non-VR models (e.g., crowbar/physcannon/bugbait) slightly up to match scaled VR arsenal.
	const float scale = ez2vr_wpn_scale.GetFloat() * ( s_physModel ? 1.0f : 1.15f );
	matrix3x4_t handRoot;
	weapon->ComputeVRGripPose( *hand, handRoot );

	matrix3x4_t fittedGrip;
	MatrixCopy( handRoot, fittedGrip );
	if ( s_supportWeapon.Get() == weapon )
	{
		const int supportHand = 1 - EZ2VR_WeaponHand();
		const matrix3x4_t *offhand = g_EZ2VRManager.GetHandWorld( supportHand );
		Vector offhandOrigin, offset;
		if ( offhand )
			MatrixGetColumn( *offhand, 3, offhandOrigin );
		if ( ez2vr_two_hand_aim.GetBool() && s_supportGripHand == supportHand && offhand &&
			ForegripOffset( *profile, scale, offset ) && CanReachForegrip( offhandOrigin ) )
		{
			const TwoHandGripProfile &thp = GetTwoHandProfile( profile->classname );
			const float pumpBack = ( s_physPumpIsForegrip && vrCfg ) ? ( s_physPoseValue * vrCfg->flRackTravel * scale ) : 0.0f;
			bool fittedOk = false;
			if ( s_supportCloseMode )
			{
				fittedOk = FitCloseSupportGrip( handRoot, *offhand, offset, s_closeGrabRelQuat, supportHand,
					thp, scale, fittedGrip, s_supportAnchor, s_supportHandMatrix, thp.holdRadius );
			}
			else if ( FitSupportGrip( handRoot, offhandOrigin, offset, fittedGrip, s_supportAnchor, s_physPumpIsForegrip, pumpBack ) )
			{
				BuildWeaponSpecificSupportMatrix( fittedGrip, s_supportAnchor, supportHand, thp, scale, s_supportHandMatrix );
				MatrixGetColumn( s_supportHandMatrix, 3, s_supportAnchor );
				fittedOk = s_supportAnchor.IsValid();
			}
			if ( fittedOk && CanReachForegrip( s_supportAnchor ) )
			{
				s_supportFingerCurl = thp.fingerCurl;
				s_supportPoseFrame = gpGlobals->framecount;
			}
			else
			{
				MatrixCopy( handRoot, fittedGrip );
				s_supportWeapon = nullptr;
				s_supportCloseMode = false;
			}
		}
		else
		{
			MatrixCopy( handRoot, fittedGrip );
			s_supportWeapon = nullptr;
			s_supportCloseMode = false;
		}
	}

	// Apply physical recoil kick on weapon root (already scaled by 0.5x when two-handed!).
	matrix3x4_t displayGrip;
	if ( s_recoilPitch > 0.01f || s_recoilBack > 0.001f )
	{
		matrix3x4_t recoilMat;
		AngleMatrix( QAngle( -s_recoilPitch, 0.0f, 0.0f ), Vector( -s_recoilBack * scale, 0.0f, 0.0f ), recoilMat );
		ConcatTransforms( fittedGrip, recoilMat, displayGrip );
	}
	else
	{
		MatrixCopy( fittedGrip, displayGrip );
	}
	MatrixCopy( displayGrip, s_displayGrip );
	BuildWeaponSpecificDominantMatrix( displayGrip, EZ2VR_WeaponHand(), profile->classname, scale, s_dominantHandWorld );

	matrix3x4_t inverseGrip, world;
	MatrixCopy( s_inverseGrip, inverseGrip );
	for ( int i = 0; i < 3; ++i )
		inverseGrip[i][3] *= scale;
	ConcatTransforms( displayGrip, inverseGrip, world );
	Vector origin;
	QAngle angles;
	MatrixAngles( world, angles, origin );
	if ( !origin.IsValid() || !angles.IsValid() )
		return;

	model->SetAbsOrigin( origin );
	model->SetAbsAngles( angles );
	if ( model->GetModelScale() != scale )
		model->SetModelScale( scale );

	const int physState = weapon->GetVRPhysState();
	if ( s_physModel )
	{
		const int travelByte = physState & EZ2VR_PHYS_TRAVEL_MASK;
		const bool slideLocked = ( physState & EZ2VR_PHYS_SLIDE_LOCKED ) != 0;
		const float rawTarget = travelByte > 0 ? clamp( ( travelByte - 1 ) / 254.0f, 0.0f, 1.0f ) : 0.0f;

		if ( s_physPoseParam >= 0 )
		{
			const bool smoothHinge = vrCfg && vrCfg->poseParamName &&
				( !Q_stricmp( vrCfg->poseParamName, "cylinder_open" ) || !Q_stricmp( vrCfg->poseParamName, "cover_open" ) );
			const bool isBowstring = vrCfg && vrCfg->poseParamName && !Q_stricmp( vrCfg->poseParamName, "string_pull" );
			if ( smoothHinge )
			{
				s_physPoseValue = Approach( rawTarget, s_physPoseValue, 9.0f * dt );
			}
			else if ( isBowstring )
			{
				s_physPoseValue = ( rawTarget > 0.01f ) ? rawTarget : Approach( 0.0f, s_physPoseValue, 22.0f * dt );
			}
			else if ( s_physPumpIsForegrip )
			{
				// SPAS-12 pump tracks off-hand directly while held; stays visibly pulled back if left in VR_OPEN!
				if ( travelByte > 0 )
					s_physPoseValue = rawTarget;
				else if ( slideLocked )
					s_physPoseValue = Approach( 0.78f, s_physPoseValue, 12.0f * dt );
				else
					s_physPoseValue = Approach( 0.0f, s_physPoseValue, 14.0f * dt );
			}
			else if ( slideLocked )
			{
				// Slide locked back on empty; pulling slide back gives realistic slingshot over-travel.
				s_physPoseValue = ( travelByte > 0 && rawTarget < 0.99f ) ? ( 0.85f + 0.15f * rawTarget ) : 1.0f;
			}
			else if ( travelByte > 0 )
			{
				s_physPoseValue = rawTarget;
			}
			else if ( s_blowbackTimer > 0.0f )
			{
				s_physPoseValue = clamp( s_blowbackTimer / 0.085f, 0.0f, 1.0f );
			}
			else
			{
				s_physPoseValue = Approach( 0.0f, s_physPoseValue, 14.0f * dt );
			}

			if ( CStudioHdr *pHdr = model->GetModelPtr() )
				model->SetPoseParameter( pHdr, s_physPoseParam, s_physPoseValue );
		}
		else if ( s_physRackSequence >= 0 )
		{
			const bool is357 = magProfile && magProfile->kind == EZ2VR_MAG_357;
			if ( is357 )
				model->SetCycle( Approach( rawTarget, model->GetCycle(), 8.0f * dt ) );
			else
				model->SetCycle( travelByte > 0 ? rawTarget : Approach( 0.0f, model->GetCycle(), 10.0f * dt ) );
		}

		if ( s_physMagBodygroup >= 0 )
		{
			const bool showPart = !( physState & EZ2VR_PHYS_ACTIVE ) || ( physState & EZ2VR_PHYS_MAG_PRESENT ) != 0;
			model->SetBodygroup( s_physMagBodygroup, showPart ? 0 : 1 );
		}
	}
	model->InvalidateBoneCache();
	s_poseFrame = gpGlobals->framecount;
	MatrixCopy( fittedGrip, s_grip );
	MatrixCopy( world, s_world );
	Vector handOrigin;
	MatrixGetColumn( handRoot, 3, handOrigin );
	const float elapsed = gpGlobals->realtime - s_previousHandTime;
	if ( s_previousHandTime >= 0.0f && elapsed > 0.001f && elapsed < 0.1f )
	{
		const Vector sample = ( handOrigin - s_previousHand ) / elapsed;
		if ( sample.LengthSqr() <= Square( 600.0f ) )
			s_velocity += ( sample - s_velocity ) * clamp( elapsed * 25.0f, 0.0f, 1.0f );
		else
			s_velocity.Init();
	}
	else
		s_velocity.Init();
	s_previousHandTime = gpGlobals->realtime;
	s_previousHand = handOrigin;

	if ( s_muzzleAttachment <= 0 )
		return;

	MDLCACHE_CRITICAL_SECTION();
	C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
	if ( !model->SetupBones( nullptr, -1, BONE_USED_BY_ATTACHMENT, gpGlobals->curtime ) ||
		!model->GetAttachment( s_muzzleAttachment, s_muzzle ) )
		return;

	Vector muzzle, forward;
	MatrixGetColumn( s_muzzle, 3, muzzle );
	MatrixGetColumn( s_muzzle, 0, forward );
	const float forwardLengthSqr = forward.LengthSqr();
	if ( !muzzle.IsValid() || !forward.IsValid() || muzzle.DistToSqr( handOrigin ) > Square( 64.0f * scale ) ||
		forwardLengthSqr < 0.01f )
		return;

	s_muzzleValid = true;

	// Dispatch discrete weapon reload/interaction haptics and Pulse Pistol electrical arc particles!
	const int eventSerial = ( physState & EZ2VR_PHYS_EVENT_SER_MASK ) >> EZ2VR_PHYS_EVENT_SER_SHIFT;
	if ( s_lastEventSerial >= 0 && s_lastEventSerial != eventSerial )
	{
		const auto eventKind = static_cast<EZ2VR_WeaponEvent_t>(
			( physState & EZ2VR_PHYS_EVENT_KIND_MASK ) >> EZ2VR_PHYS_EVENT_KIND_SHIFT );
		HandleWeaponEventFeedback( eventKind, model, s_muzzle, weapon->entindex() );
	}
	s_lastEventSerial = eventSerial;

	const bool hasPhysShotFeedback = s_physModel && ( ( physState & EZ2VR_PHYS_ACTIVE ) != 0 ||
		!Q_stricmp( profile->classname, "weapon_stunstick" ) || !Q_stricmp( profile->classname, "weapon_crowbar" ) );
	if ( !pistol && !pulse && !hasPhysShotFeedback )
		return;

	const int shotSerial = hasPhysShotFeedback
		? ( ( physState & EZ2VR_PHYS_SHOT_MASK ) >> EZ2VR_PHYS_SHOT_SHIFT )
		: ( pulse ? EZ2VR_GetPulseShotSerial( weapon ) : EZ2VR_GetPistolDisplay( weapon ) / EZ2VR_PISTOL_SHOT_STEP );
	if ( s_lastShotSerial >= 0 && s_lastShotSerial != shotSerial )
	{
		const bool twoHanded = ( physState & EZ2VR_PHYS_TWO_HANDED ) != 0 || s_supportPoseFrame == gpGlobals->framecount;
		bool doesBlowback = false;
		bool isFirearm = true;
		TriggerShotHapticsAndRecoil( profile->classname, twoHanded, s_recoilPitch, s_recoilBack, doesBlowback, isFirearm );
		if ( doesBlowback )
			s_blowbackTimer = 0.085f;

		if ( isFirearm )
		{
			QAngle muzzleAngles;
			MatrixAngles( s_muzzle, muzzleAngles );
			const bool blueEnergy = pulse || !Q_stricmp( profile->classname, "weapon_ar2" );
			const bool amberEnergy = !Q_stricmp( profile->classname, "weapon_ar2_proto" );
			unsigned char blueColor[] = { 104, 214, 255 };
			unsigned char amberColor[] = { 255, 160, 64 };
			unsigned char *customColor = blueEnergy ? blueColor : ( amberEnergy ? amberColor : nullptr );
			FX_MuzzleEffect( muzzle, muzzleAngles, 0.5f, INVALID_EHANDLE_INDEX, customColor );

			dlight_t *light = effects->CL_AllocDlight( LIGHT_INDEX_MUZZLEFLASH + weapon->entindex() );
			light->origin = muzzle;
			light->radius = 48.0f;
			light->die = gpGlobals->curtime + 0.06f;
			light->decay = light->radius / 0.06f;
			light->color.r = customColor ? customColor[0] : 255;
			light->color.g = customColor ? customColor[1] : 192;
			light->color.b = customColor ? customColor[2] : 64;
			light->color.exponent = 2;

			Vector brass;
			QAngle brassAngles;
			if ( s_brassAttachment > 0 && model->GetAttachment( s_brassAttachment, brass, brassAngles ) &&
				brass.IsValid() && brassAngles.IsValid() && brass.DistToSqr( handOrigin ) <= Square( 24.0f ) )
				tempents->EjectBrass( brass, brassAngles, muzzleAngles, 0 );
		}
	}
	s_lastShotSerial = shotSerial;
}

int EZ2VR_UpdateWeaponSupportInput( CUserCmd &cmd, const EZ2VR_InputState *input )
{
	C_BaseCombatWeapon *previous = s_supportWeapon.Get();
	const int dominant = EZ2VR_WeaponHand();
	const int offhand = 1 - dominant;
	const matrix3x4_t *mainPose = g_EZ2VRManager.GetHandWorld( dominant );
	if ( !input )
	{
		s_supportGripDown[0] = s_supportGripDown[1] = true;
		s_supportWeapon = nullptr;
	}
	else
	{
		const bool down[2] = { EZ2VR_GripDown( *input, 0 ), EZ2VR_GripDown( *input, 1 ) };
		const bool pressed = down[offhand] && !s_supportGripDown[offhand];
		s_supportGripDown[0] = down[0];
		s_supportGripDown[1] = down[1];
		if ( s_supportGripHand >= 0 && !down[s_supportGripHand] )
			s_supportGripHand = -1;

		const WeaponProfile *profile = nullptr;
		C_BaseCombatWeapon *weapon = GetTrackedWeapon( &profile );
		if ( previous && ( s_supportGripHand != offhand || weapon != previous || !ez2vr_two_hand_aim.GetBool() ) )
			s_supportWeapon = nullptr;

		// Check if off-hand is free (not holding a world prop or loose magazine) so hold-to-grab foregrip works smoothly too!
		bool offhandEmpty = true;
		if ( C_BaseHLPlayer *pHL2 = dynamic_cast<C_BaseHLPlayer *>( C_BasePlayer::GetLocalPlayer() ) )
		{
			const int st = ( offhand == HAND_LEFT ) ? pHL2->m_HL2Local.m_iVRHandStateLeft : pHL2->m_HL2Local.m_iVRHandStateRight;
			offhandEmpty = ( st == HAND_EMPTY );
		}
		const bool wantCapture = pressed || ( down[offhand] && offhandEmpty );
		if ( wantCapture && s_supportGripHand < 0 && ez2vr_two_hand_aim.GetBool() && weapon && weapon == s_weapon.Get() &&
			s_poseFrame >= 0 && gpGlobals->framecount - s_poseFrame <= 1 && mainPose )
		{
			const matrix3x4_t *offPose = g_EZ2VRManager.GetHandWorld( offhand );
			Vector offset, expected, actual, socket;
			matrix3x4_t fitted, gripRoot;
			weapon->ComputeVRGripPose( *mainPose, gripRoot );
			if ( offPose && ForegripOffset( *profile, ez2vr_wpn_scale.GetFloat(), offset ) )
			{
				MatrixGetColumn( *offPose, 3, actual );
				VectorTransform( offset, gripRoot, expected );
				const VRWeaponConfig_t *vrCfg = CBaseVRWeapon::FindVRWeaponConfig( profile->classname );
				const bool pumpIsForegrip = vrCfg && vrCfg->bPumpIsForegrip;
				const int physState = weapon->GetVRPhysState();
				const bool cyl357Open = !Q_stricmp( profile->classname, "weapon_357" ) &&
					( physState & EZ2VR_PHYS_TRAVEL_MASK ) > 128;
				const bool needsRackOrPrime = ( physState & EZ2VR_PHYS_ACTIVE ) != 0 &&
					( ( physState & EZ2VR_PHYS_CHAMBERED ) == 0 || ( physState & EZ2VR_PHYS_SLIDE_LOCKED ) != 0 );
				const bool slideCurrentlyHeld = ( physState & EZ2VR_PHYS_TRAVEL_MASK ) > 0 &&
					( physState & EZ2VR_PHYS_SLIDE_LOCKED ) == 0;
				bool nearInteract = slideCurrentlyHeld && !pumpIsForegrip;
				if ( !nearInteract && !pumpIsForegrip && EZ2VR_PhysicalMagazineRequested( profile->classname ) )
				{
					const auto *reload = EZ2VR_FindMagazineProfile( profile->classname );
					const bool hasUnprimedInteract = vrCfg && ( ( vrCfg->bHasPinPrime || vrCfg->bHasCoverFlip ) &&
						( physState & EZ2VR_PHYS_CHAMBERED ) == 0 );
					if ( reload && ( reload->requiresRack || hasUnprimedInteract ) )
					{
						Vector rack;
						VectorTransform( Vector( reload->rackForward, reload->rackLeft, reload->rackUp ) * ez2vr_wpn_scale.GetFloat(),
							gripRoot, rack );
						const float dRack = actual.DistTo( rack );
						const float dFg = actual.DistTo( expected );
						// Only yield to slide/bolt/string racking when the gun actually NEEDS racking/priming,
						// OR when the player explicitly places their hand right on the charging handle instead of the foregrip!
						if ( needsRackOrPrime || hasUnprimedInteract )
							nearInteract = ( dRack <= EZ2VR_RACK_GRAB_RADIUS );
						else
							nearInteract = ( dRack <= 3.0f && dRack + 1.5f < dFg );
					}
				}
				const TwoHandGripProfile &thp = GetTwoHandProfile( profile->classname );
				const bool closeMode = thp.closeGrip || offset.Length() < kCloseGripThreshold;
				// Close-grip (pistols/throwables) only latches on deliberate press; long-arm forward foregrips support hold-to-grab too!
				const bool allowThisCapture = pressed || ( !closeMode && offhandEmpty );
				if ( allowThisCapture && !cyl357Open && !nearInteract && CanReachForegrip( actual ) )
				{
					bool latched = false;
					const float curScale = ez2vr_wpn_scale.GetFloat();
					const float pumpBack = ( pumpIsForegrip && vrCfg ) ? ( s_physPoseValue * vrCfg->flRackTravel * curScale ) : 0.0f;
					matrix3x4_t supportMat;
					if ( closeMode )
					{
						Quaternion qDom, qOff, qOffInv, relQ;
						MatrixQuaternion( gripRoot, qDom );
						MatrixQuaternion( *offPose, qOff );
						QuaternionInvert( qOff, qOffInv );
						QuaternionMult( qOffInv, qDom, relQ );
						latched = FitCloseSupportGrip( gripRoot, *offPose, offset, relQ, offhand,
							thp, curScale, fitted, socket, supportMat, thp.grabRadius ) && CanReachForegrip( socket );
						if ( latched )
						{
							s_supportCloseMode = true;
							s_closeGrabRelQuat = relQ;
						}
					}
					else if ( actual.DistToSqr( expected ) <= Square( thp.grabRadius ) &&
						FitSupportGrip( gripRoot, actual, offset, fitted, socket, pumpIsForegrip, pumpBack ) &&
						CanReachForegrip( socket ) )
					{
						BuildWeaponSpecificSupportMatrix( fitted, socket, offhand, thp, curScale, supportMat );
						s_supportCloseMode = false;
						latched = true;
					}
					if ( latched )
					{
						s_supportGripHand = offhand;
						s_supportWeapon = weapon;
						s_supportFingerCurl = thp.fingerCurl;
						MatrixCopy( supportMat, s_supportHandMatrix );
						g_EZ2VRManager.TriggerHaptic( offhand, 0.03f, 130.0f, 0.40f );
					}
				}
			}
		}
	}
	if ( previous != s_supportWeapon.Get() )
		EZ2VR_UpdateTrackedWeapon( mainPose );
	if ( s_supportGripHand == 1 )
		cmd.buttons &= ~IN_USE;
	return s_supportGripHand;
}

int EZ2VR_GetWeaponSupportPose( Vector &anchor, matrix3x4_t &dominantGrip )
{
	if ( s_supportPoseFrame != gpGlobals->framecount || s_poseFrame != gpGlobals->framecount ||
		!s_supportWeapon.Get() || s_supportWeapon.Get() != GetTrackedWeapon() )
		return -1;
	anchor = s_supportAnchor;
	MatrixCopy( s_grip, dominantGrip );
	return s_supportGripHand;
}

int EZ2VR_GetWeaponSupportMatrix( matrix3x4_t &supportHandWorld, matrix3x4_t &dominantGrip, float &fingerCurl,
	float outDomFingers[5], bool triggerDown )
{
	if ( s_supportPoseFrame != gpGlobals->framecount || s_poseFrame != gpGlobals->framecount ||
		!s_supportWeapon.Get() || s_supportWeapon.Get() != GetTrackedWeapon() )
		return -1;
	MatrixCopy( s_supportHandMatrix, supportHandWorld );
	MatrixCopy( s_dominantHandWorld, dominantGrip );
	fingerCurl = s_supportFingerCurl;
	FillDominantFingers( s_supportWeapon->GetName(), triggerDown, outDomFingers );
	return s_supportGripHand;
}

bool EZ2VR_GetWeaponGripMatrix( matrix3x4_t &dominantGrip, float outDomFingers[5], bool triggerDown )
{
	C_BaseCombatWeapon *w = GetTrackedWeapon();
	if ( s_poseFrame != gpGlobals->framecount || !s_model.Get() || w != s_weapon.Get() || !w )
		return false;
	MatrixCopy( s_dominantHandWorld, dominantGrip );
	FillDominantFingers( w->GetName(), triggerDown, outDomFingers );
	return true;
}

int EZ2VR_GetPulseVentAnchor( Vector &anchor )
{
	C_BaseCombatWeapon *weapon = s_weapon.Get();
	C_BaseAnimating *model = s_model.Get();
	const int physState = weapon ? weapon->GetVRPhysState() : 0;
	const auto *magProfile = weapon ? EZ2VR_FindMagazineProfile( weapon->GetName() ) : nullptr;
	if ( !s_physModel || !model || !magProfile || !magProfile->requiresRack ||
		s_poseFrame != gpGlobals->framecount || s_rackAttachment <= 0 || !weapon ||
		weapon != GetTrackedWeapon() || ( physState & EZ2VR_PHYS_TRAVEL_MASK ) == 0 ||
		( physState & EZ2VR_PHYS_SLIDE_LOCKED ) != 0 )
		return -1;
	C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
	QAngle angles;
	const int offhand = 1 - EZ2VR_WeaponHand();
	const matrix3x4_t *pose = g_EZ2VRManager.GetHandWorld( offhand );
	if ( !pose || !model->GetAttachment( s_rackAttachment, anchor, angles ) || !anchor.IsValid() )
		return -1;
	Vector handOrigin;
	MatrixGetColumn( *pose, 3, handOrigin );
	const float travel = magProfile->rackTravel > 0.0f ? magProfile->rackTravel : EZ2VR_PULSE_VENT_TRAVEL;
	const float range = EZ2VR_RACK_GRAB_RADIUS + travel * ez2vr_wpn_scale.GetFloat() + 4.5f;
	return handOrigin.DistToSqr( anchor ) <= Square( range ) ? offhand : -1;
}

void EZ2VR_DrawTrackedWeapon()
{
	const WeaponProfile *profile = nullptr;
	if ( s_poseFrame == gpGlobals->framecount && s_model.Get() && GetTrackedWeapon( &profile ) == s_weapon.Get() )
	{
		C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
		s_model->DrawModel( STUDIO_RENDER );
		if ( profile )
		{
			DrawWeaponSights( profile->classname, s_model.Get(), ez2vr_wpn_scale.GetFloat() );
			// Subtle Combine foregrip grab ring on two-handed long arms when off-hand approaches the forward handguard!
			const TwoHandGripProfile &thp = GetTwoHandProfile( profile->classname );
			if ( ez2vr_two_hand_aim.GetBool() && !thp.closeGrip && s_supportWeapon.Get() != s_weapon.Get() )
			{
				Vector fgOff;
				const int offIdx = 1 - EZ2VR_WeaponHand();
				const matrix3x4_t *offPose = g_EZ2VRManager.GetHandWorld( offIdx );
				if ( offPose && ForegripOffset( *profile, ez2vr_wpn_scale.GetFloat(), fgOff ) && fgOff.Length() >= kCloseGripThreshold )
				{
					Vector fgWorld, offPos;
					VectorTransform( fgOff, s_displayGrip, fgWorld );
					MatrixGetColumn( *offPose, 3, offPos );
					const float d = offPos.DistTo( fgWorld );
					if ( d <= thp.grabRadius + 6.0f )
					{
						const bool inRange = ( d <= thp.grabRadius );
						const Color col = inRange ? Color( 255, 200, 70, 230 ) : Color( 255, 58, 46, 150 );
						Vector fwd, left, up;
						MatrixGetColumn( s_displayGrip, 0, fwd );
						MatrixGetColumn( s_displayGrip, 1, left );
						MatrixGetColumn( s_displayGrip, 2, up );
						const float r = inRange ? 1.65f : 1.35f;
						const Vector p0 = fgWorld + fwd * r;
						const Vector p1 = fgWorld + left * r;
						const Vector p2 = fgWorld - fwd * r;
						const Vector p3 = fgWorld - left * r;
						const Vector pU = fgWorld + up * r;
						const Vector pD = fgWorld - up * r;
						RenderLine( p0, p1, col, true );
						RenderLine( p1, p2, col, true );
						RenderLine( p2, p3, col, true );
						RenderLine( p3, p0, col, true );
						RenderLine( p0, pU, col, true );
						RenderLine( p2, pU, col, true );
						RenderLine( p0, pD, col, true );
						RenderLine( p2, pD, col, true );
					}
				}
			}
		}
		if ( ez2vr_weapon_debug.GetBool() )
		{
			DrawSocketAxes( s_grip, 4.0f );
			if ( s_muzzleValid )
				DrawSocketAxes( s_muzzle, 8.0f );
			matrix3x4_t rackSocket;
			if ( s_physModel && s_rackAttachment > 0 && s_model->GetAttachment( s_rackAttachment, rackSocket ) )
				DrawSocketAxes( rackSocket, 3.0f );
			Vector fgOffset;
			if ( profile && ForegripOffset( *profile, ez2vr_wpn_scale.GetFloat(), fgOffset ) )
			{
				Vector origin;
				VectorTransform( fgOffset, s_grip, origin );
				matrix3x4_t socket;
				MatrixCopy( s_grip, socket );
				MatrixSetColumn( origin, 3, socket );
				DrawSocketAxes( socket, 3.0f );
			}
		}
	}
}

bool EZ2VR_GetWeaponHudAnchor( Vector &anchor )
{
	C_BaseAnimating *model = s_model.Get();
	if ( !model || s_hudAttachment <= 0 || s_poseFrame != gpGlobals->framecount ||
		GetTrackedWeapon() != s_weapon.Get() )
		return false;

	MDLCACHE_CRITICAL_SECTION();
	C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
	QAngle angles;
	Vector hand;
	MatrixGetColumn( s_grip, 3, hand );
	if ( !model->GetAttachment( s_hudAttachment, anchor, angles ) || !anchor.IsValid() ||
		anchor.DistToSqr( hand ) > Square( 30.0f ) )
		return false;

	if ( ez2vr_left_handed.GetBool() )
	{
		Vector localHud;
		VectorITransform( anchor, s_grip, localHud );
		localHud.y = -localHud.y;
		VectorTransform( localHud, s_grip, anchor );
	}
	return anchor.IsValid();
}

void EZ2VR_ReleaseTrackedWeapon()
{
	DropModel();
	s_supportGripHand = -1;
	s_supportGripDown[0] = s_supportGripDown[1] = true;
	memset( s_commands, 0, sizeof( s_commands ) );
}

void EZ2VR_PublishWeaponCommand( CUserCmd &cmd, bool inputActive )
{
	const int commandNumber = cmd.command_number;
	if ( commandNumber <= 0 )
		return;

	EZ2VR_WeaponPoseV2 &entry = s_commands[static_cast<unsigned>( commandNumber ) % kCommandHistory];
	entry = {};
	C_BaseCombatWeapon *weapon = GetTrackedWeapon();
	if ( !weapon )
		return;

	entry.commandNumber = commandNumber;
	entry.weaponEntry = weapon->entindex();
	entry.weaponSerial = weapon->GetRefEHandle().GetSerialNumber() & ( ( 1 << NUM_NETWORKED_EHANDLE_SERIAL_NUMBER_BITS ) - 1 );
	if ( !inputActive || weapon != s_weapon.Get() || s_poseFrame < 0 ||
		gpGlobals->framecount - s_poseFrame > 1 )
		return;

	Vector origin, forward;
	MatrixGetColumn( s_muzzleValid ? s_muzzle : s_grip, 3, origin );
	MatrixGetColumn( s_muzzleValid ? s_muzzle : s_grip, 0, forward );
	if ( !s_physModel && !Q_stricmp( weapon->GetName(), "weapon_357" ) )
	{
		// Its stock muzzle attachment points across the barrel, not along it.
		MatrixGetColumn( s_grip, 0, forward );
	}
	else if ( !s_physModel && !Q_stricmp( weapon->GetName(), "weapon_smg2" ) )
	{
		// The stock attachment projects over eleven inches beyond the modeled barrel.
		VectorTransform( Vector( -0.4f, 8.3f, 0.8f ) * ez2vr_wpn_scale.GetFloat(), s_world, origin );
		MatrixGetColumn( s_grip, 0, forward );
	}
	else if ( !s_muzzleValid && !Q_stricmp( weapon->GetName(), "weapon_pistol" ) )
		return;

	VectorNormalize( forward );
	entry.tracked = 1;
	for ( int i = 0; i < 3; ++i )
	{
		entry.muzzleOrigin[i] = origin[i];
		entry.muzzleForward[i] = forward[i];
		entry.handOrigin[i] = s_grip[i][3];
		entry.handForward[i] = s_grip[i][0];
		entry.handVelocity[i] = s_velocity[i];
	}

	if ( !Q_stricmp( weapon->GetName(), "weapon_crowbar" ) || !Q_stricmp( weapon->GetName(), "weapon_stunstick" ) )
	{
		const float speedSqr = s_velocity.LengthSqr();
		if ( speedSqr < Square( 55.0f ) )
			s_swingLatched = false;
		else if ( speedSqr >= Square( VR_MELEE_SWING_SPEED ) && !s_swingLatched )
		{
			s_swingLatched = true;
			cmd.buttons |= IN_ATTACK;
		}
	}
}

bool EZ2VR_ReplacesPistolViewModel( const C_BaseCombatWeapon *weapon )
{
	return weapon && !Q_stricmp( weapon->GetName(), "weapon_pistol" ) && GetTrackedWeapon() == weapon;
}

bool EZ2VR_ReplacesWeaponViewModel( const C_BaseCombatWeapon *weapon )
{
	return weapon && GetTrackedWeapon() == weapon;
}
#endif
