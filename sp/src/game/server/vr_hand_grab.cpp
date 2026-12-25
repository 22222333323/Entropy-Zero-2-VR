#include "cbase.h"
#ifdef EZ2_VR
#include "vr_hand_grab.h"
#include "vr_server_weapon.h"
#include "vr_shared_bridge.h"
#include "filesystem.h"
#include "gamerules.h"
#include "hl2/hl2_player.h"
#include "hl2/weapon_physcannon.h"
#include "igamesystem.h"
#include "in_buttons.h"
#include "items.h"
#include "player_pickup.h"
#include "props.h"
#include "usercmd.h"
#include "vphysics_interface.h"
#pragma warning( push )
#pragma warning( disable : 4005 )
#include <windows.h>
#pragma warning( pop )
#include "tier0/memdbgon.h"

extern int gEvilImpulse101;

ConVar vr_manual_pickup( "vr_manual_pickup", "1", FCVAR_ARCHIVE,
	"Require VR hand Grip to collect items and weapons instead of auto-touch (0=off, 1=in VR, 2=always)." );
ConVar vr_grab_radius( "vr_grab_radius", "12.0", FCVAR_ARCHIVE,
	"Proximity sphere radius (Hammer units) for VR hand hover and grab.", true, 4.0f, true, 24.0f );
ConVar vr_grab_max_mass( "vr_grab_max_mass", "85.0", FCVAR_ARCHIVE,
	"Maximum physics entity mass (kg) grabbable by VR hand.", true, 1.0f, true, 500.0f );
ConVar vr_grab_break_distance( "vr_grab_break_distance", "48.0", FCVAR_ARCHIVE,
	"Maximum stretch distance (Hammer units) before a blocked held prop auto-detaches.", true, 12.0f, true, 128.0f );
ConVar vr_throw_multiplier( "vr_throw_multiplier", "1.2", FCVAR_ARCHIVE,
	"Velocity multiplier applied when throwing a released physics prop in VR.", true, 0.5f, true, 3.0f );
ConVar vr_use_trace_dist( "vr_use_trace_dist", "24.0", FCVAR_ARCHIVE,
	"Forward trace distance (Hammer units) along hand orientation for Trigger world +use.", true, 8.0f, true, 64.0f );
ConVar vr_magnet_pickup_enabled( "vr_magnet_pickup_enabled", "1", FCVAR_ARCHIVE,
	"Enable pointing distance magnet pickup so items and weapons can be pulled from the ground into VR hands." );
ConVar vr_magnet_pickup_range( "vr_magnet_pickup_range", "145.0", FCVAR_ARCHIVE,
	"Maximum pointing range (Hammer units) for VR distance magnet pickup.", true, 24.0f, true, 260.0f );
ConVar vr_magnet_pickup_cone_deg( "vr_magnet_pickup_cone_deg", "18.0", FCVAR_ARCHIVE,
	"Half-angle aim-assist cone (degrees) for VR distance magnet pickup.", true, 5.0f, true, 35.0f );
ConVar vr_magnet_pull_speed( "vr_magnet_pull_speed", "380.0", FCVAR_ARCHIVE,
	"Flight speed (units/sec) of magnetized items pulled into a VR hand.", true, 140.0f, true, 800.0f );

class CPropVRMagazine : public CPhysicsProp
{
public:
	DECLARE_CLASS( CPropVRMagazine, CPhysicsProp );
	DECLARE_DATADESC();

	bool OverridePropdata() override { return true; }
	int ObjectCaps() override { return BaseClass::ObjectCaps() & ~( FCAP_IMPULSE_USE | FCAP_USE_IN_RADIUS ); }
	int m_iAmmoCount = 0;
	int m_iAmmoType = -1;
	int m_iMagazineKind = EZ2VR_MAG_PISTOL;
};

LINK_ENTITY_TO_CLASS( prop_vr_magazine, CPropVRMagazine );
LINK_ENTITY_TO_CLASS( ez2vr_pistol_reload_prop, CPropVRMagazine );
BEGIN_DATADESC( CPropVRMagazine )
	DEFINE_FIELD( m_iAmmoCount, FIELD_INTEGER ),
	DEFINE_FIELD( m_iAmmoType, FIELD_INTEGER ),
	DEFINE_FIELD( m_iMagazineKind, FIELD_INTEGER ),
END_DATADESC()

namespace
{
	constexpr int kMaxGrabTargets = 64;
	constexpr float kMagazineCapture = 7.2f;
	constexpr float kMagazineSnapRadius = 3.4f;
	constexpr float kSpeedloaderTouchRadius = 4.2f;
	constexpr float kPouchRadius = 13.0f;
	constexpr float kSlideTravel = 3.0f;
	constexpr float kShotgunPumpBackThreshold = 0.62f;
	constexpr float kShotgunPumpForwardThreshold = 0.28f;
	constexpr float kMaxLinearThrowSpeed = 900.0f;
	constexpr float kMaxAngularThrowSpeed = 720.0f;
	const char kCartridgeModel[] = "models/weapons/vr_mags/vr_pistol_round.mdl";
	unsigned s_warnedReloadAssets = 0;
	bool s_bAllowScriptedPickup = false;

	bool ReloadModelAvailable( const char *path, unsigned warningBit )
	{
		const int index = modelinfo->GetModelIndex( path );
		if ( index > 0 && modelinfo->GetVCollide( index ) )
			return true;
		if ( !( s_warnedReloadAssets & warningBit ) )
		{
			Warning( "[EZ2VR] Reload prop '%s' or its collision hull is unavailable.\n", path );
			s_warnedReloadAssets |= warningBit;
		}
		return false;
	}

	CPropVRMagazine *SpawnReloadProp( const EZ2VR_MagazineProfile &profile, int ammoType, int rounds,
		const Vector &origin, const QAngle &rotation )
	{
		const char *path = rounds == EZ2VR_EJECTED_SPENT_HULL ? profile.spentModel :
			( rounds >= 0 || profile.spentModel ? profile.model : kCartridgeModel );
		if ( rounds == EZ2VR_EJECTED_LIVE_ROUND && profile.liveModel )
			path = profile.liveModel;
		if ( !path )
			return nullptr;
		const unsigned warningBit = rounds == EZ2VR_EJECTED_SPENT_HULL ? ( 1u << ( 16 + profile.kind ) ) :
			( path == kCartridgeModel ? 1u : ( path == profile.liveModel ? ( 1u << 31 ) : 2u << profile.kind ) );
		if ( !ReloadModelAvailable( path, warningBit ) )
			return nullptr;
		trace_t trace;
		const Vector extent( 1, 1, path == kCartridgeModel ? 0.6f : profile.halfHeight );
		UTIL_TraceHull( origin, origin, -extent, extent, MASK_SOLID_BRUSHONLY, nullptr, COLLISION_GROUP_NONE, &trace );
		if ( trace.DidHit() )
			return nullptr;

		auto *prop = static_cast<CPropVRMagazine *>( CBaseEntity::CreateNoSpawn( "prop_vr_magazine", origin, rotation ) );
		if ( !prop )
		{
			Warning( "[EZ2VR] Could not create prop_vr_magazine '%s'.\n", path );
			return nullptr;
		}
		prop->SetModelName( AllocPooledString( path ) );
		prop->m_iAmmoType = ammoType;
		prop->m_iAmmoCount = rounds;
		prop->m_iMagazineKind = profile.kind;
		prop->AddSpawnFlags( SF_PHYSPROP_DEBRIS );
		if ( DispatchSpawn( prop ) < 0 || !prop->VPhysicsGetObject() )
		{
			Warning( "[EZ2VR] Could not spawn prop_vr_magazine '%s' with physics.\n", path );
			UTIL_Remove( prop );
			return nullptr;
		}
		prop->Activate();
		prop->m_takedamage = DAMAGE_NO;
		if ( rounds < 0 )
		{
			prop->SetThink( &CBaseEntity::SUB_Remove );
			prop->SetNextThink( gpGlobals->curtime + 8.0f );
		}
		return prop;
	}

	bool ReadHandPose( CBasePlayer &player, const EZ2VR_HandSampleV1 &input, Vector &position, QAngle &rotation )
	{
		if ( !( input.flags & EZ2VR_HAND_TRACKED ) )
			return false;
		position.Init( input.origin[0], input.origin[1], input.origin[2] );
		rotation.Init( input.angles[0], input.angles[1], input.angles[2] );
		if ( !position.IsValid() || !rotation.IsValid() ||
			position.DistToSqr( player.Weapon_ShootPosition() ) > Square( 72.0f ) )
			return false;
		trace_t trace;
		UTIL_TraceLine( player.Weapon_ShootPosition(), position, MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &trace );
		return !trace.DidHit();
	}

	IPhysicsObject *FindValidPhysics( CBaseEntity &entity )
	{
		IPhysicsObject *physics = entity.VPhysicsGetObject();
		return physics && physics->GetGameData() == &entity ? physics : nullptr;
	}

	bool NearZone( CBasePlayer &player, const Vector &origin, const Vector &zone, float radius )
	{
		if ( origin.DistToSqr( zone ) > Square( radius ) )
			return false;
		trace_t trace;
		UTIL_TraceLine( origin, zone, MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &trace );
		return !trace.DidHit();
	}

	void ResetPoseHistory( VRHandState_t &hand )
	{
		hand.poseHistoryHead = 0;
		hand.poseHistoryCount = 0;
		for ( int i = 0; i < VR_HAND_VEL_HISTORY_SIZE; ++i )
		{
			hand.poseHistory[i].pos.Init();
			hand.poseHistory[i].ang.Init();
			hand.poseHistory[i].time = 0.0f;
			hand.poseHistory[i].valid = false;
		}
		hand.linearVelocity.Init();
		hand.angularVelocity.Init();
	}

	void UpdateHandVelocityBuffer( VRHandState_t &hand, const Vector &pos, const QAngle &ang, float curTime )
	{
		if ( hand.poseHistoryCount > 0 )
		{
			const int lastIdx = ( hand.poseHistoryHead + VR_HAND_VEL_HISTORY_SIZE - 1 ) % VR_HAND_VEL_HISTORY_SIZE;
			const VRHandPoseSample_t &last = hand.poseHistory[lastIdx];
			const float dt = curTime - last.time;
			if ( dt < 0.0f || dt > 0.15f || pos.DistToSqr( last.pos ) > Square( 64.0f ) )
			{
				ResetPoseHistory( hand );
			}
			else if ( dt < 0.0005f )
			{
				// Same tick; update latest sample in place without dividing by zero.
				hand.poseHistory[lastIdx].pos = pos;
				hand.poseHistory[lastIdx].ang = ang;
				return;
			}
		}

		VRHandPoseSample_t &slot = hand.poseHistory[hand.poseHistoryHead];
		slot.pos = pos;
		slot.ang = ang;
		slot.time = curTime;
		slot.valid = true;
		hand.poseHistoryHead = ( hand.poseHistoryHead + 1 ) % VR_HAND_VEL_HISTORY_SIZE;
		if ( hand.poseHistoryCount < VR_HAND_VEL_HISTORY_SIZE )
			++hand.poseHistoryCount;

		if ( hand.poseHistoryCount < 2 )
		{
			hand.linearVelocity.Init();
			hand.angularVelocity.Init();
			return;
		}

		Vector linearAccum = vec3_origin;
		Vector angularAccum = vec3_origin;
		float totalWeight = 0.0f;

		const int oldestIdx = ( hand.poseHistoryHead + VR_HAND_VEL_HISTORY_SIZE - hand.poseHistoryCount ) % VR_HAND_VEL_HISTORY_SIZE;
		for ( int i = 1; i < hand.poseHistoryCount; ++i )
		{
			const VRHandPoseSample_t &prev = hand.poseHistory[( oldestIdx + i - 1 ) % VR_HAND_VEL_HISTORY_SIZE];
			const VRHandPoseSample_t &curr = hand.poseHistory[( oldestIdx + i ) % VR_HAND_VEL_HISTORY_SIZE];
			if ( !prev.valid || !curr.valid )
				continue;
			const float dt = curr.time - prev.time;
			if ( dt < 0.001f || dt > 0.15f )
				continue;

			const Vector linVel = ( curr.pos - prev.pos ) / dt;
			if ( !linVel.IsValid() || linVel.LengthSqr() > Square( kMaxLinearThrowSpeed ) )
				continue;

			Quaternion qPrev, qCurr, qPrevConj, qDelta;
			AngleQuaternion( prev.ang, qPrev );
			AngleQuaternion( curr.ang, qCurr );
			QuaternionConjugate( qPrev, qPrevConj );
			QuaternionMult( qCurr, qPrevConj, qDelta );
			if ( qDelta.w < 0.0f )
			{
				qDelta.x = -qDelta.x;
				qDelta.y = -qDelta.y;
				qDelta.z = -qDelta.z;
				qDelta.w = -qDelta.w;
			}
			qDelta.w = clamp( qDelta.w, -1.0f, 1.0f );
			Vector axis = vec3_origin;
			float angleDeg = 0.0f;
			QuaternionAxisAngle( qDelta, axis, angleDeg );
			Vector angVel = axis.IsValid() && IsFinite( angleDeg ) ? ( axis * ( angleDeg / dt ) ) : vec3_origin;
			if ( !angVel.IsValid() || angVel.LengthSqr() > Square( kMaxAngularThrowSpeed * 2.0f ) )
				angVel.Init();

			const float weight = static_cast<float>( i );
			linearAccum += linVel * weight;
			angularAccum += angVel * weight;
			totalWeight += weight;
		}

		if ( totalWeight > 0.0f )
		{
			hand.linearVelocity = linearAccum / totalWeight;
			hand.angularVelocity = angularAccum / totalWeight;
		}
		else
		{
			hand.linearVelocity.Init();
			hand.angularVelocity.Init();
		}
	}

	struct MagazineZones
	{
		CBaseCombatWeapon *weapon = nullptr;
		const EZ2VR_MagazineProfile *profile = nullptr;
		const VRWeaponConfig_t *config = nullptr;
		QAngle rotation;
		QAngle insertRotation;
		Vector forward;
		Vector right;
		Vector up;
		Vector magwell;
		Vector slide;
		Vector ejection;
		Vector pouchHip;
		Vector pouchAlt; // Chest, shoulder, or back pouch depending on weapon pouchZone
		bool hasAltPouch = false;
		float rackTravel = kSlideTravel;
	};

	bool NearAnyPouch( CBasePlayer &player, const Vector &origin, const MagazineZones &zones )
	{
		if ( origin.DistToSqr( zones.pouchHip ) <= Square( kPouchRadius ) )
			return true;
		if ( zones.hasAltPouch && origin.DistToSqr( zones.pouchAlt ) <= Square( kPouchRadius + 1.5f ) )
			return true;
		return false;
	}

	bool IsPhysicsEntityGrabbable( CBaseEntity *pEnt, CHL2_Player &player )
	{
		if ( pEnt->GetMoveType() != MOVETYPE_VPHYSICS || !pEnt->IsSolid() ||
			pEnt->IsEFlagSet( EFL_NO_PHYSCANNON_INTERACTION ) || pEnt->HasNPCsOnIt() )
			return false;

		// Reject living bipedal NPCs / players unless they explicitly implement IPlayerPickupVPhysics (e.g. Wilson, Rollermines).
		if ( pEnt->IsPlayer() )
			return false;
		if ( pEnt->IsNPC() && !dynamic_cast<IPlayerPickupVPhysics *>( pEnt ) )
			return false;

		const auto *mag = dynamic_cast<const CPropVRMagazine *>( pEnt );
		if ( mag && mag->m_iAmmoCount < 0 )
			return false;

		IPhysicsObject *pPhys = FindValidPhysics( *pEnt );
		if ( !pPhys || pPhys->GetShadowController() != nullptr )
			return false;
		if ( pPhys->GetGameFlags() & ( FVPHYSICS_PLAYER_HELD | FVPHYSICS_CONSTRAINT_STATIC ) )
			return false;

		if ( !pPhys->IsMoveable() )
		{
			CPhysicsProp *pProp = dynamic_cast<CPhysicsProp *>( pEnt );
			if ( !pProp || !pProp->HasSpawnFlags( SF_PHYSPROP_ENABLE_ON_PHYSCANNON ) )
				return false;
		}

		const float mass = PhysGetEntityMass( pEnt );
		if ( mass > vr_grab_max_mass.GetFloat() )
			return false;

		if ( !Pickup_OnAttemptPhysGunPickup( pEnt, &player, PICKED_UP_BY_PLAYER ) )
			return false;

		return true;
	}

	void DetachHandProp( CHL2_Player *player, VRHandState_t &hand, bool bThrow )
	{
		CBaseEntity *pHeld = hand.hHeldEntity.Get();
		if ( hand.pGrabController && hand.pGrabController->GetAttached() )
		{
			hand.pGrabController->DetachEntity( !bThrow );
		}
		if ( pHeld && !pHeld->IsMarkedForDeletion() )
		{
			IPhysicsObject *pPhys = FindValidPhysics( *pHeld );
			bool actuallyThrown = false;
			if ( bThrow && pPhys && pPhys->IsMoveable() )
			{
				Vector propCenter;
				pPhys->GetPosition( &propCenter, nullptr );
				const Vector offset = propCenter - hand.worldPos;
				const Vector omegaRad = hand.angularVelocity * ( M_PI_F / 180.0f );
				const Vector tangentialVel = CrossProduct( omegaRad, offset );

				Vector throwVel = ( hand.linearVelocity + tangentialVel ) * vr_throw_multiplier.GetFloat();
				const float linSpeed = throwVel.Length();
				if ( linSpeed > kMaxLinearThrowSpeed )
					throwVel *= ( kMaxLinearThrowSpeed / linSpeed );

				AngularImpulse localAngVel = vec3_origin;
				if ( hand.angularVelocity.IsValid() )
				{
					pPhys->WorldToLocalVector( &localAngVel, hand.angularVelocity );
					const float angSpeed = localAngVel.Length();
					if ( angSpeed > kMaxAngularThrowSpeed )
						localAngVel *= ( kMaxAngularThrowSpeed / angSpeed );
				}
				pPhys->SetVelocity( &throwVel, &localAngVel );
				actuallyThrown = true;
			}
			if ( player )
				Pickup_OnPhysGunDrop( pHeld, player, actuallyThrown ? THROWN_BY_PLAYER : DROPPED_BY_PLAYER );
		}

		hand.hHeldEntity = nullptr;
		if ( hand.state == HAND_HOLDING_PROP )
			hand.state = HAND_EMPTY;
	}

	void ClearMagnetPull( VRHandState_t &hand )
	{
		if ( CBaseEntity *pMag = hand.hMagnetEntity.Get() )
		{
			if ( !pMag->IsMarkedForDeletion() && hand.iMagnetSavedCollisionGroup >= 0 )
				pMag->SetCollisionGroup( hand.iMagnetSavedCollisionGroup );
		}
		hand.hMagnetEntity = nullptr;
		hand.flMagnetStartTime = 0.0f;
		hand.bMagnetIsProp = false;
		hand.iMagnetSavedCollisionGroup = -1;
	}

	// Returns pickup priority tier: 3 = weapons & ammo, 2 = health/suit/battery items, 1 = physics props
	int ClassifyPickupTier( CBaseEntity *pEnt )
	{
		if ( !pEnt )
			return 0;
		if ( dynamic_cast<CBaseCombatWeapon *>( pEnt ) != nullptr )
			return 3;
		if ( const auto *vrMag = dynamic_cast<const CPropVRMagazine *>( pEnt ) )
			return vrMag->m_iAmmoCount > 0 ? 3 : 1;
		if ( dynamic_cast<CItem *>( pEnt ) != nullptr )
		{
			const char *cls = pEnt->GetClassname();
			if ( cls && ( !Q_strnicmp( cls, "item_ammo_", 10 ) || !Q_strnicmp( cls, "item_box_", 9 ) ||
				!Q_strnicmp( cls, "item_rpg_round", 14 ) || !Q_strnicmp( cls, "item_ar2_", 9 ) ||
				!Q_strnicmp( cls, "item_ml_grenade", 15 ) ) )
			{
				return 3;
			}
			return 2;
		}
		return 1;
	}

	CBaseEntity *FindHandGrabCandidate( CHL2_Player &player, VRHandState_t &hand, float &outDist )
	{
		outDist = 0.0f;
		const float touchRadius = vr_grab_radius.GetFloat();
		CBaseEntity *pList[kMaxGrabTargets];

		// Tier 0: Direct physical touch sphere around the palm (still prefers ammo/weapons over adjacent crates)
		{
			const int count = UTIL_EntitiesInSphere( pList, kMaxGrabTargets, hand.worldPos, touchRadius, 0 );
			CBaseEntity *pBestTouch = nullptr;
			float bestTouchScore = 1e9f;
			float bestTouchDist = touchRadius;
			for ( int k = 0; k < count; ++k )
			{
				CBaseEntity *pEnt = pList[k];
				if ( !EZ2VR_CanHandGrabEntity( pEnt, hand, player ) )
					continue;
				Vector nearest;
				pEnt->CollisionProp()->CalcNearestPoint( hand.worldPos, &nearest );
				const float dist = hand.worldPos.DistTo( nearest );
				if ( dist > touchRadius )
					continue;
				trace_t tr;
				UTIL_TraceLine( hand.worldPos, nearest, MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &tr );
				if ( tr.DidHit() && tr.m_pEnt != pEnt )
					continue;
				const int tier = ClassifyPickupTier( pEnt );
				// Priority bonus pulls weapons/ammo ahead of overlapping wooden crates or barrels in reach
				const float tierPenalty = ( tier >= 3 ) ? 0.0f : ( tier == 2 ? 2.0f : 6.0f );
				const float score = dist + tierPenalty;
				if ( score < bestTouchScore )
				{
					bestTouchScore = score;
					bestTouchDist = dist;
					pBestTouch = pEnt;
				}
			}
			if ( pBestTouch )
			{
				outDist = bestTouchDist;
				return pBestTouch;
			}
		}

		// Tier 1: Pointing distance magnet cone (no bending down required; prioritizes ammo & weapons!)
		if ( !vr_magnet_pickup_enabled.GetBool() )
			return nullptr;

		const float maxRange = vr_magnet_pickup_range.GetFloat();
		const float baseConeDeg = vr_magnet_pickup_cone_deg.GetFloat();
		Vector handForward;
		AngleVectors( hand.worldAng, &handForward );
		if ( !handForward.IsValid() || VectorNormalize( handForward ) < 0.01f )
			return nullptr;

		trace_t trWall;
		UTIL_TraceLine( hand.worldPos, hand.worldPos + handForward * maxRange,
			MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &trWall );
		const float maxReach = MIN( maxRange, trWall.fraction * maxRange + 8.0f );
		if ( maxReach <= touchRadius )
			return nullptr;

		// Also run an entity ray trace so tiny items in cluttered rooms are never missed by sphere cap
		trace_t trEnt;
		UTIL_TraceLine( hand.worldPos, hand.worldPos + handForward * maxReach,
			MASK_SHOT | CONTENTS_DEBRIS, &player, COLLISION_GROUP_NONE, &trEnt );

		const Vector searchCenter = hand.worldPos + handForward * ( maxReach * 0.5f );
		const float searchRadius = maxReach * 0.55f + 16.0f;
		int count = UTIL_EntitiesInSphere( pList, kMaxGrabTargets, searchCenter, searchRadius, 0 );
		if ( trEnt.m_pEnt && count < kMaxGrabTargets )
		{
			bool already = false;
			for ( int k = 0; k < count; ++k )
			{
				if ( pList[k] == trEnt.m_pEnt ) { already = true; break; }
			}
			if ( !already )
				pList[count++] = trEnt.m_pEnt;
		}

		CBaseEntity *pBestMagnet = nullptr;
		float bestScore = 1e9f;
		float bestDist = maxRange;

		for ( int k = 0; k < count; ++k )
		{
			CBaseEntity *pEnt = pList[k];
			if ( !EZ2VR_CanHandGrabEntity( pEnt, hand, player ) )
				continue;

			const int tier = ClassifyPickupTier( pEnt );
			const float entMaxRange = ( tier >= 2 ) ? maxRange : MIN( maxRange, 125.0f );
			const Vector targetCenter = pEnt->WorldSpaceCenter();
			Vector toEnt = targetCenter - hand.worldPos;
			const float dist = VectorNormalize( toEnt );
			if ( dist < 1.0f || dist > entMaxRange )
				continue;

			// Extra +4 deg cone forgiveness for small ground ammo/weapons/medkits
			const float coneDeg = ( tier >= 3 ) ? MIN( 38.0f, baseConeDeg + 4.5f )
				: ( tier == 2 ? MIN( 36.0f, baseConeDeg + 2.5f ) : baseConeDeg );
			const float minCos = cosf( DEG2RAD( coneDeg ) );
			const float dot = DotProduct( handForward, toEnt );
			if ( dot < minCos )
				continue;

			trace_t trLos;
			UTIL_TraceLine( hand.worldPos, targetCenter, MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &trLos );
			if ( trLos.DidHit() && trLos.m_pEnt != pEnt )
				continue;

			const float normAngle = clamp( ( 1.0f - dot ) / MAX( 0.001f, 1.0f - minCos ), 0.0f, 1.0f );
			const float normDist = clamp( dist / MAX( 1.0f, maxRange ), 0.0f, 1.0f );
			const float priorityPenalty = ( tier >= 3 ) ? 0.0f : ( tier == 2 ? 0.16f : 0.48f );
			const float directHitBonus = ( trEnt.m_pEnt == pEnt ) ? -0.10f : 0.0f;
			const float score = priorityPenalty + normAngle * 0.55f + normDist * 0.18f + directHitBonus;
			if ( score < bestScore )
			{
				bestScore = score;
				bestDist = dist;
				pBestMagnet = pEnt;
			}
		}

		if ( pBestMagnet )
			outDist = bestDist;
		return pBestMagnet;
	}

	bool AttachHandProp( CHL2_Player &player, VRHandState_t &hand, CBaseEntity &ent );

	bool CollectOrCatchEntity( CHL2_Player &player, VRHandState_t &hand, CBaseEntity *pTarget,
		int dominantHand, bool allowAttachProp, bool &outSwitchedDominantWeapon )
	{
		outSwitchedDominantWeapon = false;
		if ( !pTarget || pTarget->IsMarkedForDeletion() )
			return false;

		// Case 1: Target is CItem (Health / Ammo / Battery)
		if ( CItem *pItem = dynamic_cast<CItem *>( pTarget ) )
		{
			if ( pItem->VRManualPickup( &player ) )
			{
				hand.hHoveredEntity = nullptr;
				hand.state = HAND_EMPTY;
				hand.bClaimedGrip = true;
				return true;
			}
			if ( allowAttachProp && IsPhysicsEntityGrabbable( pItem, player ) )
				return AttachHandProp( player, hand, *pItem );
			return false;
		}
		// Case 2: Target is loose CBaseCombatWeapon
		if ( CBaseCombatWeapon *pWeapon = dynamic_cast<CBaseCombatWeapon *>( pTarget ) )
		{
			if ( pWeapon->VRManualPickup( &player ) )
			{
				hand.hHoveredEntity = nullptr;
				hand.bClaimedGrip = true;
				if ( player.GetActiveWeapon() == pWeapon && !pWeapon->IsEffectActive( EF_NODRAW ) )
				{
					if ( player.m_VRHands[dominantHand].state == HAND_HOLDING_PROP )
						DetachHandProp( &player, player.m_VRHands[dominantHand], false );
					player.m_VRHands[dominantHand].hHoveredEntity = nullptr;
					player.m_VRHands[dominantHand].state = HAND_HOLDING_WEAPON;
					if ( hand.handIndex == dominantHand )
						outSwitchedDominantWeapon = true;
				}
				hand.state = HAND_EMPTY;
				return true;
			}
			if ( allowAttachProp && IsPhysicsEntityGrabbable( pWeapon, player ) )
				return AttachHandProp( player, hand, *pWeapon );
			return false;
		}
		// Case 3: Target is CPhysicsProp / physics entity
		if ( allowAttachProp && IsPhysicsEntityGrabbable( pTarget, player ) )
			return AttachHandProp( player, hand, *pTarget );
		return false;
	}

	void StartMagnetPull( CHL2_Player &player, VRHandState_t &hand, CBaseEntity *pTarget )
	{
		ClearMagnetPull( hand );
		if ( !pTarget || pTarget->IsMarkedForDeletion() )
			return;

		const bool isPickup = ( dynamic_cast<CItem *>( pTarget ) != nullptr ) ||
			( dynamic_cast<CBaseCombatWeapon *>( pTarget ) != nullptr );
		hand.hMagnetEntity = pTarget;
		hand.flMagnetStartTime = gpGlobals->curtime;
		hand.bMagnetIsProp = !isPickup;
		hand.bClaimedGrip = true;
		hand.hHoveredEntity = pTarget;

		if ( IPhysicsObject *pPhys = FindValidPhysics( *pTarget ) )
		{
			if ( !pPhys->IsMoveable() )
			{
				CPhysicsProp *pProp = dynamic_cast<CPhysicsProp *>( pTarget );
				if ( pProp && pProp->HasSpawnFlags( SF_PHYSPROP_ENABLE_ON_PHYSCANNON ) )
					pPhys->EnableMotion( true );
			}
			if ( pPhys->IsMoveable() )
			{
				hand.iMagnetSavedCollisionGroup = pTarget->GetCollisionGroup();
				pTarget->SetCollisionGroup( COLLISION_GROUP_DEBRIS );
				pPhys->Wake();
				Vector toHand = hand.worldPos - pTarget->WorldSpaceCenter();
				const float dist = VectorNormalize( toHand );
				const float launchSpeed = clamp( vr_magnet_pull_speed.GetFloat(), 140.0f, 800.0f );
				Vector vel = toHand * launchSpeed + Vector( 0.0f, 0.0f, MIN( 95.0f, dist * 0.65f ) );
				AngularImpulse angVel( 0.0f, 0.0f, 0.0f );
				pPhys->SetVelocity( &vel, &angVel );
			}
		}

		player.EmitSound( "HL2Player.Use" );
	}

	bool UpdateMagnetFlight( CHL2_Player &player, VRHandState_t &hand, int dominantHand, bool &outSwitchedDominantWeapon )
	{
		outSwitchedDominantWeapon = false;
		CBaseEntity *pMag = hand.hMagnetEntity.Get();
		if ( !pMag || pMag->IsMarkedForDeletion() || pMag->IsEffectActive( EF_NODRAW ) ||
			pMag->GetMoveParent() != nullptr )
		{
			ClearMagnetPull( hand );
			return false;
		}
		// Abort if another hand already grabbed it
		if ( player.m_VRHands[1 - hand.handIndex].hHeldEntity.Get() == pMag )
		{
			ClearMagnetPull( hand );
			return false;
		}

		const float elapsed = gpGlobals->curtime - hand.flMagnetStartTime;
		const Vector curPos = pMag->WorldSpaceCenter();
		Vector toHand = hand.worldPos - curPos;
		const float dist = VectorNormalize( toHand );

		const float catchRadius = hand.bMagnetIsProp ? 20.0f : 18.0f;
		const float maxFlightTime = hand.bMagnetIsProp ? 0.70f : 0.55f;

		if ( dist <= catchRadius || elapsed >= maxFlightTime )
		{
			const bool isProp = hand.bMagnetIsProp;
			const bool gripHeld = hand.bGripPressed;
			ClearMagnetPull( hand );

			if ( !isProp )
			{
				CollectOrCatchEntity( player, hand, pMag, dominantHand, gripHeld, outSwitchedDominantWeapon );
			}
			else if ( gripHeld && dist <= catchRadius + 10.0f )
			{
				CollectOrCatchEntity( player, hand, pMag, dominantHand, true, outSwitchedDominantWeapon );
			}
			return true;
		}

		// Guide the flying entity smoothly toward the player's VR palm every tick
		const float pullSpeed = clamp( vr_magnet_pull_speed.GetFloat(), 140.0f, 800.0f );
		IPhysicsObject *pPhys = FindValidPhysics( *pMag );
		if ( pPhys && pPhys->IsMoveable() )
		{
			pPhys->Wake();
			const float guidedSpeed = ( dist < 36.0f ) ? MAX( 160.0f, pullSpeed * ( dist / 36.0f ) ) : pullSpeed;
			const float liftZ = ( dist > 28.0f ) ? MIN( 55.0f, dist * 0.35f ) : 0.0f;
			Vector vel = toHand * guidedSpeed + Vector( 0.0f, 0.0f, liftZ );
			pPhys->SetVelocityInstantaneous( &vel, nullptr );
		}
		else
		{
			// Non-physics map-placed CItem/weapon: smoothly glide directly to hand
			const float step = MIN( dist, pullSpeed * MAX( 0.001f, gpGlobals->frametime ) );
			pMag->SetAbsOrigin( pMag->GetAbsOrigin() + toHand * step );
		}
		hand.hHoveredEntity = pMag;
		hand.state = HAND_HOVERING;
		return true;
	}

	void CancelHandState( CHL2_Player *player, VRHandState_t &hand )
	{
		ClearMagnetPull( hand );
		DetachHandProp( player, hand, false );
		hand.hHoveredEntity = nullptr;
		hand.hTriggerUseEntity = nullptr;
		hand.bSlideHeld = false;
		hand.bSlideAttempted = false;
		hand.bSlideRacked = false;
		hand.flSlideTravel = 0.0f;
		hand.bGripPressed = false;
		hand.bGripJustPressed = false;
		hand.bGripJustReleased = false;
		hand.bTriggerPressed = false;
		hand.bTriggerJustPressed = false;
		hand.bTriggerJustReleased = false;
		if ( hand.state != HAND_HOLDING_WEAPON )
			hand.state = HAND_EMPTY;
	}

	bool AttachHandProp( CHL2_Player &player, VRHandState_t &hand, CBaseEntity &ent )
	{
		IPhysicsObject *pPhys = FindValidPhysics( ent );
		if ( !pPhys )
			return false;

		if ( !pPhys->IsMoveable() )
		{
			CPhysicsProp *pProp = dynamic_cast<CPhysicsProp *>( &ent );
			if ( pProp && pProp->HasSpawnFlags( SF_PHYSPROP_ENABLE_ON_PHYSCANNON ) )
				pPhys->EnableMotion( true );
			else
				return false;
		}

		if ( !hand.pGrabController )
			hand.pGrabController = new CGrabController();
		else if ( hand.pGrabController->GetAttached() )
			hand.pGrabController->DetachEntity( false );

		if ( ent.GetCollisionGroup() == COLLISION_GROUP_DEBRIS )
			ent.SetCollisionGroup( COLLISION_GROUP_INTERACTIVE_DEBRIS );

		Pickup_OnPhysGunPickup( &ent, &player, PICKED_UP_BY_PLAYER );
		hand.pGrabController->AttachEntity( &player, &ent, pPhys, false, hand.worldPos, false );
		if ( !hand.pGrabController->GetAttached() )
			return false;

		hand.pGrabController->SetVRHandGrabAnchor( hand.worldPos, hand.worldAng );
		hand.hHeldEntity = &ent;
		hand.hHoveredEntity = nullptr;
		hand.state = HAND_HOLDING_PROP;
		hand.bClaimedGrip = true;
		return true;
	}

	bool IsWorldUseEntity( CBaseEntity *pEnt )
	{
		if ( !pEnt || pEnt->IsWorld() || pEnt->IsPlayer() || pEnt->IsMarkedForDeletion() )
			return false;
		const int caps = pEnt->ObjectCaps();
		if ( !( caps & ( FCAP_IMPULSE_USE | FCAP_CONTINUOUS_USE | FCAP_ONOFF_USE | FCAP_DIRECTIONAL_USE ) ) )
			return false;
		// Keep Trigger +use strictly separated from loose pickup items, loose weapons, and plain physics props.
		if ( dynamic_cast<CItem *>( pEnt ) || dynamic_cast<CBaseCombatWeapon *>( pEnt ) || dynamic_cast<CPhysicsProp *>( pEnt ) )
			return false;
		return true;
	}

	CBaseEntity *FindHandUseEntity( CHL2_Player &player, const VRHandState_t &hand )
	{
		Vector handForward;
		AngleVectors( hand.worldAng, &handForward );
		const float traceDist = vr_use_trace_dist.GetFloat();
		const Vector traceEnd = hand.worldPos + handForward * traceDist;
		const int useableContents = MASK_SOLID | CONTENTS_DEBRIS | CONTENTS_PLAYERCLIP;

		trace_t tr;
		UTIL_TraceLine( hand.worldPos, traceEnd, useableContents, &player, COLLISION_GROUP_NONE, &tr );
		if ( tr.m_pEnt )
		{
			CBaseEntity *pCand = tr.m_pEnt;
			while ( pCand && !IsWorldUseEntity( pCand ) )
				pCand = pCand->GetMoveParent();
			if ( IsWorldUseEntity( pCand ) )
				return pCand;
		}

		// Small fallback sphere along the 24-unit ray for small buttons/switches/NPCs.
		CBaseEntity *pList[kMaxGrabTargets];
		const Vector sphereCenter = hand.worldPos + handForward * ( traceDist * 0.5f );
		const int count = UTIL_EntitiesInSphere( pList, kMaxGrabTargets, sphereCenter, traceDist * 0.5f, 0 );
		CBaseEntity *pBest = nullptr;
		float bestDistSqr = Square( traceDist );
		for ( int i = 0; i < count; ++i )
		{
			CBaseEntity *pEnt = pList[i];
			if ( !IsWorldUseEntity( pEnt ) )
				continue;
			Vector nearest;
			pEnt->CollisionProp()->CalcNearestPoint( traceEnd, &nearest );
			const Vector toEnt = nearest - hand.worldPos;
			const float distSqr = toEnt.LengthSqr();
			if ( distSqr > bestDistSqr )
				continue;
			if ( distSqr > 1.0f && DotProduct( toEnt, handForward ) < 0.0f )
				continue;
			trace_t los;
			UTIL_TraceLine( hand.worldPos, nearest, MASK_SOLID_BRUSHONLY, &player, COLLISION_GROUP_NONE, &los );
			if ( los.DidHit() && los.m_pEnt != pEnt )
				continue;
			bestDistSqr = distSqr;
			pBest = pEnt;
		}
		return pBest;
	}

	void UpdateHandTriggerUse( CHL2_Player &player, VRHandState_t &hand )
	{
		if ( hand.state == HAND_HOLDING_WEAPON || hand.state == HAND_HOLDING_PROP || hand.bSlideHeld )
		{
			hand.hTriggerUseEntity = nullptr;
			return;
		}
		if ( !hand.bTriggerPressed && !hand.bTriggerJustPressed && !hand.bTriggerJustReleased )
			return;
		if ( player.GetMoveType() == MOVETYPE_LADDER )
			return;

		CBaseEntity *pUseEntity = nullptr;
		if ( hand.bTriggerJustReleased && hand.hTriggerUseEntity.Get() )
			pUseEntity = hand.hTriggerUseEntity.Get();
		else
			pUseEntity = FindHandUseEntity( player, hand );

		if ( !pUseEntity || !IsWorldUseEntity( pUseEntity ) )
		{
			if ( hand.bTriggerJustReleased )
				hand.hTriggerUseEntity = nullptr;
			return;
		}

		const int caps = pUseEntity->ObjectCaps();
		variant_t emptyVariant;

		if ( hand.bTriggerJustPressed )
		{
			if ( !pUseEntity->MyNPCPointer() )
				player.EmitSound( "HL2Player.Use" );
		}

		if ( ( hand.bTriggerPressed && ( caps & FCAP_CONTINUOUS_USE ) ) ||
			( hand.bTriggerJustPressed && ( caps & ( FCAP_IMPULSE_USE | FCAP_ONOFF_USE ) ) ) )
		{
			if ( caps & FCAP_CONTINUOUS_USE )
				player.SetVRUsingFlag();
			pUseEntity->AcceptInput( "Use", &player, &player, emptyVariant, USE_TOGGLE );
#ifdef EZ
			player.OnUseEntity( pUseEntity );
#endif
			hand.hTriggerUseEntity = pUseEntity;
		}
		else if ( hand.bTriggerJustReleased && ( caps & FCAP_ONOFF_USE ) )
		{
			pUseEntity->AcceptInput( "Use", &player, &player, emptyVariant, USE_TOGGLE );
			hand.hTriggerUseEntity = nullptr;
		}

		if ( hand.bTriggerJustReleased )
			hand.hTriggerUseEntity = nullptr;
	}

	class CVRGrabSystem : public CAutoGameSystem
	{
	public:
		CVRGrabSystem() : CAutoGameSystem( "EZ2VRHandGrab" ) {}

		void LevelShutdownPreEntity() override
		{
			if ( CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() ) )
			{
				EZ2VR_ShutdownHandStates( pPlayer, pPlayer->m_VRHands );
			}
			ResetTransient();
			s_warnedReloadAssets = 0;
			vrSession = false;
		}

		void OnSave() override
		{
			if ( CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() ) )
			{
				for ( int i = 0; i < 2; ++i )
					CancelHandState( pPlayer, pPlayer->m_VRHands[i] );
			}
			ResetTransient();
		}

		void ResetTransient()
		{
			hasCommandSample = false;
			lastCommandNumber = 0;
			lastButtons = 0;
			memset( &lastSample, 0, sizeof( lastSample ) );
			reloadWeapon = nullptr;
			twoHandWeapon = nullptr;
			reloadHeld = true;
			altFireHeld = true;
			cylinderTiltArmed = false;
			cylinderOpenTime = 0.0f;
			cylinderDumpCooldown = 0.0f;
			hkSlapCooldown = 0.0f;
			vrKickPending = false;
			vrKickHasAim = false;
			vrKickExpireTime = 0.0f;
		}

		bool hasCommandSample = false;
		int lastCommandNumber = 0;
		int lastButtons = 0;
		EZ2VR_HandsV1 lastSample = {};
		EHANDLE reloadWeapon;
		EHANDLE twoHandWeapon;
		bool reloadHeld = true;
		bool altFireHeld = true;
		bool cylinderTiltArmed = false;
		float cylinderOpenTime = 0.0f;
		float cylinderDumpCooldown = 0.0f;
		float hkSlapCooldown = 0.0f;
		bool vrKickPending = false;
		bool vrKickHasAim = false;
		Vector vrKickOrigin = vec3_origin;
		Vector vrKickDir = Vector( 1.0f, 0.0f, 0.0f );
		float vrKickExpireTime = 0.0f;
		bool vrSession = false;
	};

	CVRGrabSystem s_grab;

	void SyncPlayerLocalHandData( CHL2_Player &player )
	{
		player.SyncVRHandLocalData();
	}
}

CEZ2VRScopedScriptedPickup::CEZ2VRScopedScriptedPickup() : m_prev( s_bAllowScriptedPickup )
{
	s_bAllowScriptedPickup = true;
}

CEZ2VRScopedScriptedPickup::~CEZ2VRScopedScriptedPickup()
{
	s_bAllowScriptedPickup = m_prev;
}

void EZ2VR_InitHandStates( VRHandState_t hands[2] )
{
	for ( int i = 0; i < 2; ++i )
	{
		VRHandState_t &h = hands[i];
		h.handIndex = i;
		h.worldPos.Init();
		h.worldAng.Init();
		h.linearVelocity.Init();
		h.angularVelocity.Init();
		h.state = HAND_EMPTY;
		h.hHoveredEntity = nullptr;
		h.hHeldEntity = nullptr;
		h.pGrabController = nullptr;
		h.bGripPressed = false;
		h.bGripJustPressed = false;
		h.bGripJustReleased = false;
		h.bTriggerPressed = false;
		h.bTriggerJustPressed = false;
		h.bTriggerJustReleased = false;
		h.hTriggerUseEntity = nullptr;
		h.bTracked = false;
		h.bClaimedGrip = false;
		h.bSlideHeld = false;
		h.bSlideAttempted = false;
		h.bSlideRacked = false;
		h.flSlideStart = 0.0f;
		h.flSlideTravel = 0.0f;
		h.hMagnetEntity = nullptr;
		h.flMagnetStartTime = 0.0f;
		h.bMagnetIsProp = false;
		h.iMagnetSavedCollisionGroup = -1;
		ResetPoseHistory( h );
	}
}

void EZ2VR_ShutdownHandStates( CHL2_Player *player, VRHandState_t hands[2] )
{
	for ( int i = 0; i < 2; ++i )
	{
		CancelHandState( player, hands[i] );
		if ( hands[i].pGrabController )
		{
			delete hands[i].pGrabController;
			hands[i].pGrabController = nullptr;
		}
		ResetPoseHistory( hands[i] );
	}
	if ( player )
		SyncPlayerLocalHandData( *player );
}

bool EZ2VR_ShouldBlockAutoTouch( CBasePlayer *pPlayer )
{
	if ( !pPlayer || !pPlayer->IsPlayer() )
		return false;
	if ( s_bAllowScriptedPickup || gEvilImpulse101 )
		return false;
	const int mode = vr_manual_pickup.GetInt();
	if ( mode <= 0 )
		return false;
	if ( mode >= 2 )
		return true;
	return EZ2VR_HasLocalVRSession();
}

bool EZ2VR_HasLocalVRSession()
{
	return s_grab.vrSession;
}

bool EZ2VR_IsRackingWeapon( const CBaseCombatWeapon *weapon )
{
	if ( s_grab.reloadWeapon.Get() != weapon )
		return false;
	CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() );
	if ( !pPlayer )
		return false;
	return pPlayer->m_VRHands[HAND_LEFT].bSlideHeld || pPlayer->m_VRHands[HAND_RIGHT].bSlideHeld;
}

float EZ2VR_GetWeaponRackTravel( const CBaseCombatWeapon *weapon )
{
	if ( s_grab.reloadWeapon.Get() != weapon )
		return -1.0f;
	CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() );
	if ( !pPlayer )
		return -1.0f;
	const float left = pPlayer->m_VRHands[HAND_LEFT].bSlideHeld ? pPlayer->m_VRHands[HAND_LEFT].flSlideTravel : -1.0f;
	const float right = pPlayer->m_VRHands[HAND_RIGHT].bSlideHeld ? pPlayer->m_VRHands[HAND_RIGHT].flSlideTravel : -1.0f;
	return MAX( left, right );
}

bool EZ2VR_IsWeaponTwoHanded( const CBaseCombatWeapon *weapon )
{
	return weapon && s_grab.vrSession && s_grab.twoHandWeapon.Get() == weapon;
}

bool EZ2VR_IsOffhandTriggerJustPressed( const CBasePlayer *player )
{
	const CHL2_Player *pHL2 = dynamic_cast<const CHL2_Player *>( player );
	if ( !pHL2 || !s_grab.hasCommandSample || !s_grab.vrSession )
		return false;
	const int offHand = 1 - clamp( s_grab.lastSample.dominantHand, 0, 1 );
	return pHL2->m_VRHands[offHand].bTriggerJustPressed;
}

CBaseEntity *EZ2VR_GetPlayerHeldEntity( CBasePlayer *pPlayer )
{
	CHL2_Player *pHL2 = dynamic_cast<CHL2_Player *>( pPlayer );
	if ( !pHL2 )
		return nullptr;
	if ( CBaseEntity *pLeft = pHL2->m_VRHands[HAND_LEFT].hHeldEntity.Get() )
		return pLeft;
	if ( CBaseEntity *pRight = pHL2->m_VRHands[HAND_RIGHT].hHeldEntity.Get() )
		return pRight;
	return nullptr;
}

bool EZ2VR_IsPlayerHoldingEntity( CBasePlayer *pPlayer, CBaseEntity *pEnt )
{
	CHL2_Player *pHL2 = dynamic_cast<CHL2_Player *>( pPlayer );
	if ( !pHL2 || !pEnt )
		return false;
	return pHL2->m_VRHands[HAND_LEFT].hHeldEntity.Get() == pEnt ||
		pHL2->m_VRHands[HAND_RIGHT].hHeldEntity.Get() == pEnt;
}

float EZ2VR_GetHeldObjectMass( CBasePlayer *pPlayer, IPhysicsObject *pHeldObject )
{
	CHL2_Player *pHL2 = dynamic_cast<CHL2_Player *>( pPlayer );
	if ( !pHL2 || !pHeldObject )
		return 0.0f;
	for ( int i = 0; i < 2; ++i )
	{
		if ( pHL2->m_VRHands[i].pGrabController )
		{
			const float mass = pHL2->m_VRHands[i].pGrabController->GetSavedMass( pHeldObject );
			if ( mass > 0.0f )
				return mass;
		}
	}
	return 0.0f;
}

void EZ2VR_ForceDropHeldObjects( CBasePlayer *pPlayer, CBaseEntity *pOnlyIfHoldingThis )
{
	CHL2_Player *pHL2 = dynamic_cast<CHL2_Player *>( pPlayer );
	if ( !pHL2 )
		return;
	for ( int i = 0; i < 2; ++i )
	{
		VRHandState_t &hand = pHL2->m_VRHands[i];
		if ( !hand.hHeldEntity.Get() )
			continue;
		if ( !pOnlyIfHoldingThis || hand.hHeldEntity.Get() == pOnlyIfHoldingThis )
			DetachHandProp( pHL2, hand, false );
	}
	SyncPlayerLocalHandData( *pHL2 );
}

bool EZ2VR_CanHandGrabEntity( CBaseEntity *pEnt, VRHandState_t &hand, CHL2_Player &player )
{
	if ( !pEnt || pEnt == &player || pEnt->IsWorld() || pEnt->IsMarkedForDeletion() ||
		pEnt->IsEffectActive( EF_NODRAW ) || pEnt->GetMoveParent() != nullptr ||
		pEnt == player.GetGroundEntity() )
		return false;

	const VRHandState_t &otherHand = player.m_VRHands[1 - hand.handIndex];
	if ( otherHand.hHeldEntity.Get() == pEnt )
		return false;

	// Category 2 (Pickups / CItem): health kits, vials, suit batteries, ammo boxes
	if ( CItem *pItem = dynamic_cast<CItem *>( pEnt ) )
	{
		if ( !pItem->IsSolid() || pItem->HasSpawnFlags( SF_ITEM_NO_PLAYER_PICKUP ) )
			return false;
		if ( !pItem->ItemCanBeTouchedByPlayer( &player ) )
			return false;
		return true;
	}

	// Category 3 (Loose Weapons): CBaseCombatWeapon with no owner
	if ( CBaseCombatWeapon *pWeapon = dynamic_cast<CBaseCombatWeapon *>( pEnt ) )
	{
		if ( pWeapon->GetOwner() != nullptr || pWeapon->IsDissolving() ||
			pWeapon->HasSpawnFlags( SF_WEAPON_NO_PLAYER_PICKUP ) )
			return false;
		return true;
	}

	// Category 1 (Physics Props / Physics Entities)
	return IsPhysicsEntityGrabbable( pEnt, player );
}

void EZ2VR_PrecacheReloadProps( const char *classname )
{
	const auto *profile = EZ2VR_FindMagazineProfile( classname );
	if ( !profile || !profile->model )
		return;
	if ( g_pFullFileSystem->FileExists( profile->model, "GAME" ) )
		CBaseEntity::PrecacheModel( profile->model );
	const char *ejectedModel = profile->spentModel ? profile->spentModel : kCartridgeModel;
	if ( ( profile->requiresRack || profile->spentModel ) && g_pFullFileSystem->FileExists( ejectedModel, "GAME" ) )
		CBaseEntity::PrecacheModel( ejectedModel );
	if ( profile->liveModel && g_pFullFileSystem->FileExists( profile->liveModel, "GAME" ) )
		CBaseEntity::PrecacheModel( profile->liveModel );
}

bool EZ2VR_EjectReloadProp( const EZ2VR_MagazineProfile &profile, int ammoType, int rounds,
	const Vector &origin, const QAngle &rotation )
{
	CPropVRMagazine *prop = SpawnReloadProp( profile, ammoType, rounds, origin, rotation );
	if ( !prop )
		return false;
	Vector right, up;
	AngleVectors( rotation, nullptr, &right, &up );
	Vector velocity = rounds < 0 ? right * 55.0f + up * 25.0f : -up * 35.0f;
	prop->VPhysicsGetObject()->SetVelocity( &velocity, nullptr );
	return true;
}

void EZ2VR_UpdateHandGrabs( CBasePlayer &player, CUserCmd &cmd )
{
	if ( g_pGameRules->IsMultiplayer() || &player != UTIL_GetLocalPlayer() )
		return;

	CHL2_Player *pHL2 = dynamic_cast<CHL2_Player *>( &player );
	if ( !pHL2 )
		return;

	const HMODULE client = GetModuleHandleA( "client.dll" );
	const auto read = client ? reinterpret_cast<EZ2VR_ReadHandsV1Fn>( GetProcAddress( client, "EZ2VR_ReadHandsV1" ) ) : nullptr;
	EZ2VR_HandsV1 sample = {};
	if ( !read || !read( cmd.command_number, sizeof( sample ), &sample ) ||
		sample.commandNumber != cmd.command_number || sample.dominantHand < 0 || sample.dominantHand > 1 )
	{
		s_grab.hasCommandSample = false;
		return;
	}

	s_grab.vrSession = ( sample.hands[0].flags & EZ2VR_HAND_VR_SESSION ) != 0;
	s_grab.hasCommandSample = true;
	s_grab.lastCommandNumber = cmd.command_number;
	s_grab.lastButtons = cmd.buttons;
	s_grab.lastSample = sample;

	// Suppress stock reload when a physical-reload weapon is equipped.
	CBaseCombatWeapon *weapon = player.GetActiveWeapon();
	if ( EZ2VR_PhysicalMagazineProfile( weapon, &player ) )
		cmd.buttons &= ~IN_RELOAD;

	// Separate +use from Grip in VR when on foot (allow vehicle/train/ladder exit via IN_USE).
	if ( s_grab.vrSession && !player.GetVehicle() && player.GetMoveType() != MOVETYPE_LADDER &&
		!pHL2->IsVRControllingTrain() )
	{
		cmd.buttons &= ~IN_USE;
	}

	// Block weapon firing while actively racking a slide (except SPAS-12 which allows firing while holding pump forward).
	const bool shotgunBracedPump = weapon && FClassnameIs( weapon, "weapon_shotgun" ) &&
		( sample.hands[1 - sample.dominantHand].flags & EZ2VR_HAND_WEAPON_SUPPORT ) != 0;
	if ( !shotgunBracedPump && ( pHL2->m_VRHands[HAND_LEFT].bSlideHeld || pHL2->m_VRHands[HAND_RIGHT].bSlideHeld ) )
		cmd.buttons &= ~( IN_ATTACK | IN_ATTACK2 );

	// SMG1 underbarrel grenade trigger on the off-hand while gripping foregrip_attach!
	const int offHandIdx = 1 - sample.dominantHand;
	const bool offhandSupport = ( sample.hands[offHandIdx].flags & EZ2VR_HAND_WEAPON_SUPPORT ) != 0;
	const bool offhandTriggerNow = ( sample.hands[offHandIdx].flags & EZ2VR_HAND_TRIGGER ) != 0;
	if ( weapon && offhandSupport && offhandTriggerNow && !pHL2->m_VRHands[offHandIdx].bTriggerPressed )
	{
		const VRWeaponConfig_t *cfg = weapon->GetVRConfig();
		if ( cfg && cfg->bHasUnderbarrelTrigger )
			cmd.buttons |= IN_ATTACK2;
	}
}

void EZ2VR_PlayerPostThink( CHL2_Player &player )
{
	if ( g_pGameRules->IsMultiplayer() || &player != UTIL_GetLocalPlayer() )
		return;

	if ( !player.IsAlive() || player.GetVehicle() || ( player.GetFlags() & ( FL_FROZEN | FL_ATCONTROLS ) ) ||
		player.GetMoveType() == MOVETYPE_NOCLIP || !s_grab.hasCommandSample )
	{
		for ( int i = 0; i < 2; ++i )
			CancelHandState( &player, player.m_VRHands[i] );
		SyncPlayerLocalHandData( player );
		return;
	}

	const EZ2VR_HandsV1 &sample = s_grab.lastSample;
	const int dominantHand = sample.dominantHand;
	const int offHand = 1 - dominantHand;

	CBaseCombatWeapon *weapon = player.GetActiveWeapon();
	const bool weaponActiveInHand = ( weapon != nullptr ) && !weapon->IsEffectActive( EF_NODRAW );
	const EZ2VR_MagazineProfile *profile = weaponActiveInHand ? EZ2VR_PhysicalMagazineProfile( weapon, &player ) : nullptr;
	if ( s_grab.reloadWeapon.Get() != ( profile ? weapon : nullptr ) )
	{
		for ( int i = 0; i < 2; ++i )
		{
			player.m_VRHands[i].bSlideHeld = false;
			player.m_VRHands[i].bSlideAttempted = false;
			player.m_VRHands[i].bSlideRacked = false;
			player.m_VRHands[i].flSlideTravel = 0.0f;
		}
		s_grab.reloadWeapon = profile ? weapon : nullptr;
		s_grab.cylinderTiltArmed = false;
	}

	// Step A: Update controller transforms, velocity ring buffers, and button edges for both hands.
	for ( int i = 0; i < 2; ++i )
	{
		VRHandState_t &hand = player.m_VRHands[i];
		hand.handIndex = i;
		const EZ2VR_HandSampleV1 &in = sample.hands[i];

		const bool prevGrip = hand.bGripPressed;
		const bool prevTrigger = hand.bTriggerPressed;
		const bool currGrip = ( in.flags & EZ2VR_HAND_GRIP ) != 0;
		const bool currTrigger = ( in.flags & EZ2VR_HAND_TRIGGER ) != 0;

		hand.bGripPressed = currGrip;
		hand.bGripJustPressed = currGrip && !prevGrip;
		hand.bGripJustReleased = !currGrip && prevGrip;

		hand.bTriggerPressed = currTrigger;
		hand.bTriggerJustPressed = currTrigger && !prevTrigger;
		hand.bTriggerJustReleased = !currTrigger && prevTrigger;

		if ( !currGrip && ( in.flags & EZ2VR_HAND_TRACKED ) )
			hand.bClaimedGrip = false;

		Vector pos;
		QAngle ang;
		hand.bTracked = ReadHandPose( player, in, pos, ang );
		if ( hand.bTracked )
		{
			hand.worldPos = pos;
			hand.worldAng = ang;
			UpdateHandVelocityBuffer( hand, pos, ang, gpGlobals->curtime );
		}
		else
		{
			ResetPoseHistory( hand );
		}
	}

	// Compute physical-reload weapon zones if an enrolled physical weapon is in the dominant hand.
	MagazineZones zones;
	Vector muzzle, forward;
	const bool offhandBraced = ( sample.hands[offHand].flags & EZ2VR_HAND_WEAPON_SUPPORT ) != 0;
	const VRWeaponConfig_t *weaponCfg = weapon ? weapon->GetVRConfig() : nullptr;
	s_grab.twoHandWeapon = ( weaponActiveInHand && offhandBraced ) ? weapon : nullptr;
	if ( weapon )
		weapon->SetVRTwoHanded( weaponActiveInHand && offhandBraced );

	const bool allowZonesWhileBraced = weaponCfg && weaponCfg->bPumpIsForegrip;
	if ( profile && ( !offhandBraced || allowZonesWhileBraced ) && player.m_VRHands[dominantHand].bTracked &&
		EZ2VR_ResolveWeaponAimForCommand( weapon, &player, s_grab.lastCommandNumber, muzzle, forward ) == EZ2VR_AIM_TRACKED )
	{
		const ConVarRef scaleCvar( "ez2vr_wpn_scale", true );
		const float scale = scaleCvar.IsValid() ? clamp( scaleCvar.GetFloat(), 0.5f, 2.0f ) : 1.0f;
		const Vector &dominantPos = player.m_VRHands[dominantHand].worldPos;
		if ( offhandBraced && allowZonesWhileBraced && forward.IsValid() && forward.LengthSqr() > 0.01f )
		{
			// For two-handed pump weapons (SPAS-12), align zones with the actual braced barrel vector,
			// not the dominant wrist angle which can diverge 30-60 deg from the shotgun barrel!
			Vector domUp;
			AngleVectors( player.m_VRHands[dominantHand].worldAng, nullptr, nullptr, &domUp );
			zones.forward = forward;
			VectorNormalize( zones.forward );
			zones.right = CrossProduct( zones.forward, domUp );
			if ( zones.right.LengthSqr() < 0.001f )
				zones.right = CrossProduct( zones.forward, Vector( 0, 0, 1 ) );
			VectorNormalize( zones.right );
			zones.up = CrossProduct( zones.right, zones.forward );
			VectorNormalize( zones.up );
			VectorAngles( zones.forward, zones.up, zones.rotation );
		}
		else
		{
			zones.rotation = player.m_VRHands[dominantHand].worldAng;
			AngleVectors( zones.rotation, &zones.forward, &zones.right, &zones.up );
		}
		const Vector left = -zones.right;
		zones.insertRotation = zones.rotation;
		if ( profile->kind == EZ2VR_MAG_CROSSBOW || profile->kind == EZ2VR_MAG_RPG )
			VectorAngles( zones.up, zones.forward, zones.insertRotation );
		zones.weapon = weapon;
		zones.profile = profile;
		zones.config = weaponCfg;
		zones.magwell = dominantPos + ( zones.forward * profile->magForward + left * profile->magLeft + zones.up * profile->magUp ) * scale;
		zones.slide = dominantPos + ( zones.forward * profile->rackForward + left * profile->rackLeft + zones.up * profile->rackUp ) * scale;
		zones.rackTravel = ( profile->rackTravel > 0.0f ? profile->rackTravel : kSlideTravel ) * scale;
		zones.ejection = zones.slide + zones.right * ( 2.0f * scale );

		// Sync 1:1 with the client's stationary, labeled body-locked AMMO pouch!
		const Vector eyePos = player.Weapon_ShootPosition();
		bool gotClientPouch = false;
		if ( const HMODULE clientMod = GetModuleHandleA( "client.dll" ) )
		{
			const auto readPouch = reinterpret_cast<EZ2VR_ReadPouchPosV1Fn>( GetProcAddress( clientMod, "EZ2VR_ReadPouchPosV1" ) );
			float pPos[3] = {};
			if ( readPouch && readPouch( pPos ) )
			{
				Vector synced( pPos[0], pPos[1], pPos[2] );
				if ( synced.IsValid() && synced.DistToSqr( eyePos ) <= Square( 72.0f ) )
				{
					zones.pouchHip = synced;
					zones.hasAltPouch = false;
					gotClientPouch = true;
				}
			}
		}
		if ( !gotClientPouch )
		{
			Vector eyeFwd, eyeRight;
			AngleVectors( QAngle( 0, player.EyeAngles().y, 0 ), &eyeFwd, &eyeRight, nullptr );
			const float sideSign = ( dominantHand == HAND_LEFT ) ? 1.0f : -1.0f; // Offhand hip
			zones.pouchHip = eyePos + eyeFwd * 3.0f + eyeRight * ( sideSign * 9.5f ) - Vector( 0, 0, 25.0f );
			zones.hasAltPouch = false;
		}
	}

	// Physical weapon reload button (A / IN_RELOAD), Bolt Release (A/B when slide locked back),
	// .357 cylinder toggle / upward dump / sideways wrist flick shut, and MP5K HK slap!
	const bool reloadPressed = ( s_grab.lastButtons & IN_RELOAD ) != 0;
	const bool altFirePressed = ( s_grab.lastButtons & IN_ATTACK2 ) != 0;
	const bool reloadJustPressed = reloadPressed && !s_grab.reloadHeld;
	const bool altFireJustPressed = altFirePressed && !s_grab.altFireHeld;

	if ( zones.weapon && profile->kind == EZ2VR_MAG_357 )
	{
		if ( reloadJustPressed )
		{
			EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_TOGGLE_CYLINDER, zones.magwell, zones.rotation );
			s_grab.cylinderTiltArmed = true;
			s_grab.cylinderOpenTime = gpGlobals->curtime;
			s_grab.cylinderDumpCooldown = gpGlobals->curtime + 0.12f;
		}
		const bool cylOpen = ( weapon->GetVRPhysState() & EZ2VR_PHYS_TRAVEL_MASK ) > 128;
		bool dumpedThisTick = false;
		if ( cylOpen )
		{
			const VRHandState_t &domHand = player.m_VRHands[dominantHand];
			// Effortless spent-brass ejection on gentle upward tilt (~15 deg) or wrist shake/flick;
			// steeper upward tilt (~38 deg) or firmer shake also dumps remaining live rounds.
			if ( gpGlobals->curtime >= s_grab.cylinderDumpCooldown )
			{
				const float backSpeed = DotProduct( domHand.linearVelocity, -zones.forward );
				const float vertSpeed = fabsf( domHand.linearVelocity.z );
				const bool gentleDump = zones.forward.z >= 0.25f || backSpeed >= 38.0f || vertSpeed >= 45.0f;
				const bool forceDumpLive = zones.forward.z >= 0.62f || backSpeed >= 75.0f || vertSpeed >= 80.0f;
				if ( gentleDump )
				{
					if ( EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_DUMP_CYLINDER,
						zones.magwell, zones.rotation, forceDumpLive ? 1 : 0 ) )
					{
						s_grab.cylinderDumpCooldown = gpGlobals->curtime + 0.25f;
						dumpedThisTick = true;
					}
				}
			}
			// Flicking dominant wrist sideways snaps the open cylinder shut!
			if ( !dumpedThisTick && ( gpGlobals->curtime - s_grab.cylinderOpenTime ) > 0.25f )
			{
				const float angSpeed = domHand.angularVelocity.Length();
				// Cylinder is open to the left (+Y); snapping wrist right (+right) or sharp roll flick closes it.
				const float snapRightSpeed = DotProduct( domHand.linearVelocity, zones.right );
				if ( angSpeed >= VR_CYLINDER_FLICK_SPEED || snapRightSpeed >= 75.0f )
				{
					EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_CLOSE_CYLINDER, zones.magwell, zones.rotation );
				}
			}
		}
	}
	else
	{
		s_grab.cylinderTiltArmed = false;
		if ( zones.weapon && weaponCfg )
		{
			// Bolt Release: when slide is locked back with a fresh mag inserted, pressing Bolt Release (Reload or B on pistols) chambers!
			const bool slideLockedWithMag = weaponCfg->bSupportsBoltRelease &&
				weapon->IsVRSlideLockedBack() && weapon->IsVRMagazineInserted() && weapon->Clip1() > 0;
			const bool pistolBoltBtn = FClassnameIs( weapon, "weapon_pistol" ) && altFireJustPressed;
			if ( slideLockedWithMag && ( reloadJustPressed || pistolBoltBtn ) )
			{
				EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_BOLT_RELEASE, zones.ejection, zones.rotation );
			}
			else if ( profile->model && profile->roundsPerDraw == 0 && reloadJustPressed )
			{
				EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_EJECT_MAG, zones.magwell, zones.rotation );
			}

			// MP5K HK Slap: fast off-hand downward/inward slap across locked cocking handle!
			if ( weaponCfg->bSupportsHKSlap && weapon->IsVRSlideLockedBack() && gpGlobals->curtime >= s_grab.hkSlapCooldown )
			{
				const VRHandState_t &off = player.m_VRHands[offHand];
				if ( off.bTracked && off.state != HAND_HOLDING_PROP && !off.bSlideHeld &&
					NearZone( player, off.worldPos, zones.slide, 7.0f ) )
				{
					const float downSpeed = DotProduct( off.linearVelocity, -zones.up );
					const float inwardSpeed = DotProduct( off.linearVelocity, zones.right );
					const float slapSpeed = off.linearVelocity.Length();
					if ( slapSpeed >= VR_HK_SLAP_SPEED && ( downSpeed >= 35.0f || inwardSpeed >= 35.0f ) )
					{
						if ( EZ2VR_ApplyMagazineAction( weapon, player, EZ2VR_HK_SLAP, zones.ejection, zones.rotation ) )
							s_grab.hkSlapCooldown = gpGlobals->curtime + 0.35f;
					}
				}
			}
		}
	}
	s_grab.reloadHeld = reloadPressed;
	s_grab.altFireHeld = altFirePressed;

	// Execute Steps B-E independently for each hand.
	for ( int i = 0; i < 2; ++i )
	{
		VRHandState_t &hand = player.m_VRHands[i];
		const EZ2VR_HandSampleV1 &in = sample.hands[i];
		const bool isOffhand = ( i == offHand );
		const MagazineZones *reload = ( isOffhand && zones.weapon ) ? &zones : nullptr;

		// Two-handed weapon support claims this hand (except SPAS-12 where gripping foregrip ALSO drives pump!).
		if ( ( in.flags & EZ2VR_HAND_WEAPON_SUPPORT ) && !( reload && reload->config && reload->config->bPumpIsForegrip ) )
		{
			DetachHandProp( &player, hand, false );
			hand.hHoveredEntity = nullptr;
			hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
			hand.flSlideTravel = 0.0f;
			hand.state = HAND_EMPTY;
			continue;
		}

		// Check if this hand is occupied by an equipped weapon.
		if ( !isOffhand && weaponActiveInHand )
		{
			if ( hand.state == HAND_HOLDING_PROP )
				DetachHandProp( &player, hand, false );
			hand.hHoveredEntity = nullptr;
			hand.state = HAND_HOLDING_WEAPON;
			continue;
		}
		else if ( hand.state == HAND_HOLDING_WEAPON )
		{
			hand.state = HAND_EMPTY;
		}

		if ( !hand.bTracked )
		{
			CancelHandState( &player, hand );
			continue;
		}

		// Handle S.L.A.M arming cover flip via off-hand trigger or grip near cover.
		if ( reload && reload->config && reload->config->bHasCoverFlip && hand.state != HAND_HOLDING_PROP &&
			( hand.bTriggerJustPressed || hand.bGripJustPressed ) &&
			NearZone( player, hand.worldPos, reload->slide, 8.0f ) )
		{
			if ( EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_FLIP_COVER, reload->slide, reload->rotation ) )
			{
				hand.bClaimedGrip = true;
				continue;
			}
		}

		// Handle Frag & Xen Relay Grenade physical pin pull (> 4.0f units away from pin_bone).
		if ( reload && reload->config && reload->config->bHasPinPrime && hand.state != HAND_HOLDING_PROP &&
			!reload->weapon->IsVRChambered() &&
			( hand.bSlideHeld || ( hand.bGripJustPressed && NearZone( player, hand.worldPos, reload->slide, 6.0f ) ) ) )
		{
			hand.hHoveredEntity = nullptr;
			hand.state = HAND_EMPTY;
			if ( !hand.bGripPressed )
			{
				hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
				hand.flSlideTravel = 0.0f;
			}
			else
			{
				if ( !hand.bSlideHeld )
				{
					hand.bClaimedGrip = true;
					hand.bSlideHeld = true;
					hand.flSlideStart = 0.0f;
				}
				const float pullDist = hand.worldPos.DistTo( reload->slide );
				hand.flSlideTravel = clamp( pullDist / VR_GRENADE_PIN_PULL_DIST, 0.0f, 1.0f );
				if ( pullDist > VR_GRENADE_PIN_PULL_DIST )
				{
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_PIN_PULL, reload->slide, reload->rotation );
					hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
					hand.flSlideTravel = 0.0f;
				}
			}
			continue;
		}

		// Handle offhand slide / vent / pump / crossbow-string racking for physical reload weapons.
		if ( hand.bSlideHeld && !reload )
		{
			hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
			hand.flSlideTravel = 0.0f;
		}
		const bool pumpBracedNow = reload && reload->config && reload->config->bPumpIsForegrip &&
			( in.flags & EZ2VR_HAND_WEAPON_SUPPORT ) != 0;
		const bool isShotgunPump = reload && reload->profile->kind == EZ2VR_MAG_SHOTGUN;
		const float rackGrabRadius = ( pumpBracedNow || isShotgunPump ) ? VR_FOREGRIP_GRAB_RADIUS : EZ2VR_RACK_GRAB_RADIUS;
		if ( reload && reload->profile->requiresRack && hand.state != HAND_HOLDING_PROP &&
			( hand.bSlideHeld || pumpBracedNow ||
				( hand.bGripJustPressed && NearZone( player, hand.worldPos, reload->slide, rackGrabRadius ) ) ) )
		{
			const float rackTether = rackGrabRadius + reload->rackTravel + 5.0f;
			hand.hHoveredEntity = nullptr;
			hand.state = HAND_EMPTY;
			if ( !hand.bGripPressed )
			{
				if ( isShotgunPump )
				{
					// If the player pumped back and released near forward, finish chambering cleanly so it can't stall open.
					if ( ( hand.bSlideRacked || reload->weapon->IsVRSlideLockedBack() ) &&
						hand.flSlideTravel <= kShotgunPumpForwardThreshold + 0.12f )
					{
						EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_FORWARD, reload->ejection, reload->rotation );
					}
				}
				else if ( hand.bSlideRacked && reload->profile->kind != EZ2VR_MAG_CROSSBOW &&
					NearZone( player, hand.worldPos, reload->slide, rackTether ) )
				{
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_FORWARD, reload->ejection, reload->rotation );
				}
				hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
				hand.flSlideTravel = 0.0f;
			}
			else if ( isShotgunPump )
			{
				// Measure SPAS-12 pump position directly relative to the dominant grip along the braced barrel axis!
				const Vector &domPos = player.m_VRHands[dominantHand].worldPos;
				const float along = DotProduct( hand.worldPos - domPos, reload->forward );
				const bool chamberOpen = reload->weapon->IsVRSlideLockedBack();
				if ( !hand.bSlideHeld )
				{
					hand.bClaimedGrip = true;
					hand.bSlideHeld = true;
					hand.bSlideRacked = chamberOpen;
					hand.bSlideAttempted = chamberOpen;
					// If grabbing an already-open pump to push it forward, anchor the forward stop ahead of the hand.
					hand.flSlideStart = chamberOpen ? ( along + reload->rackTravel * 0.75f ) : along;
				}
				else if ( !chamberOpen && along > hand.flSlideStart )
				{
					// Continuously track forward stop so pushing forward always cleanly returns travel to 0.0!
					hand.flSlideStart = along;
				}
				else if ( chamberOpen && along > hand.flSlideStart )
				{
					hand.flSlideStart = along;
				}

				hand.flSlideTravel = clamp( ( hand.flSlideStart - along ) / MAX( 0.5f, reload->rackTravel ), 0.0f, 1.0f );
				if ( !pumpBracedNow && !NearZone( player, hand.worldPos, reload->slide, rackTether ) )
				{
					hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
					hand.flSlideTravel = 0.0f;
				}
				else if ( !hand.bSlideAttempted && !chamberOpen && hand.flSlideTravel >= kShotgunPumpBackThreshold )
				{
					hand.bSlideAttempted = true;
					hand.bSlideRacked = EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_BACK, reload->ejection, reload->rotation );
				}
				else if ( ( hand.bSlideRacked || chamberOpen ) && hand.flSlideTravel <= kShotgunPumpForwardThreshold )
				{
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_FORWARD, reload->ejection, reload->rotation );
					hand.bSlideRacked = false;
					hand.bSlideAttempted = false;
				}
				else if ( !chamberOpen && hand.flSlideTravel <= kShotgunPumpForwardThreshold )
				{
					// Allow consecutive pumping without letting go of the SPAS-12 pump forend!
					hand.bSlideAttempted = false;
				}
			}
			else
			{
				const float along = DotProduct( hand.worldPos - reload->slide, reload->forward );
				if ( !hand.bSlideHeld )
				{
					hand.bClaimedGrip = true;
					hand.bSlideHeld = true;
					hand.flSlideStart = along;
				}
				hand.flSlideTravel = clamp( ( hand.flSlideStart - along ) / MAX( 0.5f, reload->rackTravel ), 0.0f, 1.0f );
				if ( !NearZone( player, hand.worldPos, reload->slide, rackTether ) )
				{
					hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
					hand.flSlideTravel = 0.0f;
				}
				else if ( !hand.bSlideAttempted && hand.flSlideTravel >= VR_SLIDE_CHAMBER_THRESHOLD )
				{
					hand.bSlideAttempted = true;
					hand.bSlideRacked = EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_BACK, reload->ejection, reload->rotation );
					if ( reload->profile->kind == EZ2VR_MAG_CROSSBOW && hand.bSlideRacked )
					{
						// Crossbow string locks immediately into the sear on reaching >= 0.85f!
						EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_RACK_FORWARD, reload->ejection, reload->rotation );
						hand.bSlideHeld = hand.bSlideAttempted = hand.bSlideRacked = false;
						hand.flSlideTravel = 0.0f;
					}
				}
			}
			continue;
		}

		// Continue active distance-magnet pull flight before searching new candidates
		if ( hand.hMagnetEntity.Get() != nullptr )
		{
			bool switchedDom = false;
			if ( UpdateMagnetFlight( player, hand, dominantHand, switchedDom ) )
			{
				if ( switchedDom )
					continue;
				if ( hand.state == HAND_HOLDING_PROP )
				{
					// Caught prop this tick; fall through to Step D/E holding update
				}
				else
				{
					continue;
				}
			}
		}

		// Step B: Proximity + Prioritized Pointing Magnet Candidate Search (when HAND_EMPTY or HAND_HOVERING)
		float hoverDist = 0.0f;
		const bool handInPouch = reload && reload->profile->model &&
			NearAnyPouch( player, hand.worldPos, *reload ) &&
			player.GetAmmoCount( reload->weapon->GetPrimaryAmmoType() ) > 0;
		if ( hand.state == HAND_EMPTY || hand.state == HAND_HOVERING )
		{
			CBaseEntity *pCandidate = handInPouch ? nullptr : FindHandGrabCandidate( player, hand, hoverDist );
			hand.hHoveredEntity = pCandidate;
			hand.state = pCandidate ? HAND_HOVERING : HAND_EMPTY;
		}

		// Step C: Grip Initiation (bGripJustPressed == true)
		if ( hand.bGripJustPressed && ( hand.state == HAND_EMPTY || hand.state == HAND_HOVERING ) )
		{
			// Priority 1: Offhand hip/chest/shoulder/back ammo pouch draw for physical reload weapons.
			bool handledPouch = false;
			if ( reload && reload->profile->model && NearAnyPouch( player, hand.worldPos, *reload ) )
			{
				hand.bClaimedGrip = true;
				handledPouch = true;
				const int ammoType = reload->weapon->GetPrimaryAmmoType();
				const int capacity = reload->profile->roundsPerDraw > 0 ? reload->profile->roundsPerDraw : reload->weapon->GetMaxClip1();
				const int rounds = MIN( capacity, player.GetAmmoCount( ammoType ) );
				if ( rounds > 0 )
				{
					CPropVRMagazine *mag = SpawnReloadProp( *reload->profile, ammoType, rounds, hand.worldPos, hand.worldAng );
					if ( mag && AttachHandProp( player, hand, *mag ) )
						player.RemoveAmmo( rounds, ammoType );
					else if ( mag )
						UTIL_Remove( mag );
				}
			}

			if ( !handledPouch && hand.state == HAND_HOVERING && hand.hHoveredEntity.Get() != nullptr )
			{
				CBaseEntity *pTarget = hand.hHoveredEntity.Get();
				const float directThreshold = vr_grab_radius.GetFloat() + 3.0f;
				if ( hoverDist > directThreshold )
				{
					// Distant hovered target: launch smooth magnet flight into player's VR hand!
					StartMagnetPull( player, hand, pTarget );
					continue;
				}
				else
				{
					bool switchedDom = false;
					CollectOrCatchEntity( player, hand, pTarget, dominantHand, true, switchedDom );
					if ( switchedDom )
						continue;
				}
			}
		}

		// Step D & Step E: Active Physics Holding & Release / Throw
		if ( hand.state == HAND_HOLDING_PROP )
		{
			CBaseEntity *pHeld = hand.hHeldEntity.Get();
			IPhysicsObject *pPhys = pHeld ? FindValidPhysics( *pHeld ) : nullptr;
			if ( !pHeld || pHeld->IsMarkedForDeletion() || pHeld->IsEffectActive( EF_NODRAW ) ||
				!pPhys || !pPhys->IsMoveable() || !hand.pGrabController ||
				hand.pGrabController->GetAttached() != pHeld )
			{
				DetachHandProp( &player, hand, false );
				continue;
			}

			hand.pGrabController->SetVRHandTransform( hand.worldPos, hand.worldAng );

			auto *mag = dynamic_cast<CPropVRMagazine *>( pHeld );
			const bool reloadProp = reload && mag && mag->m_iAmmoCount >= 0;
			const bool compatibleMag = reloadProp && mag->m_iMagazineKind == reload->profile->kind &&
				mag->m_iAmmoType == reload->weapon->GetPrimaryAmmoType();

			// Contact snap-insertion: pushing a magazine/shell/bolt/rocket/speedloader directly into mag_well snaps it in!
			if ( compatibleMag && hand.bGripPressed )
			{
				Vector currentPos;
				pPhys->GetPosition( &currentPos, nullptr );
				const float snapRadius = ( reload->profile->kind == EZ2VR_MAG_357 ) ? kSpeedloaderTouchRadius : kMagazineSnapRadius;
				if ( NearZone( player, hand.worldPos, reload->magwell, snapRadius + 1.5f ) &&
					NearZone( player, currentPos, reload->magwell, snapRadius ) &&
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_INSERT_MAG,
						reload->magwell, reload->insertRotation, mag->m_iAmmoCount ) )
				{
					DetachHandProp( &player, hand, false );
					UTIL_Remove( mag );
					continue;
				}
			}

			// Step E: Release & Throw (bGripJustReleased or grip no longer pressed)
			if ( hand.bGripJustReleased || !hand.bGripPressed )
			{
				Vector currentPos;
				pPhys->GetPosition( &currentPos, nullptr );

				// Magazine insert into weapon magwell on release inside capture trigger volume
				if ( compatibleMag && NearZone( player, hand.worldPos, reload->magwell, kMagazineCapture ) &&
					NearZone( player, currentPos, reload->magwell, kMagazineCapture ) &&
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_INSERT_MAG,
						reload->magwell, reload->insertRotation, mag->m_iAmmoCount ) )
				{
					DetachHandProp( &player, hand, false );
					UTIL_Remove( mag );
					continue;
				}
				// Return magazine rounds to hip/chest/shoulder/back pouch
				if ( reloadProp && NearAnyPouch( player, hand.worldPos, *reload ) &&
					NearAnyPouch( player, currentPos, *reload ) )
				{
					mag->m_iAmmoCount -= player.GiveAmmo( mag->m_iAmmoCount, mag->m_iAmmoType, false );
					DetachHandProp( &player, hand, false );
					if ( mag->m_iAmmoCount <= 0 )
						UTIL_Remove( mag );
					continue;
				}

				DetachHandProp( &player, hand, true );
				continue;
			}

			// Magnetic magazine guide blend near magwell while holding a compatible magazine.
			if ( compatibleMag )
			{
				Vector targetPos;
				QAngle targetAng;
				hand.pGrabController->GetVRTargetPose( targetPos, targetAng );
				if ( NearZone( player, targetPos, reload->magwell, kMagazineCapture ) &&
					EZ2VR_ApplyMagazineAction( reload->weapon, player, EZ2VR_CHECK_INSERT,
						reload->magwell, reload->insertRotation, mag->m_iAmmoCount ) )
				{
					const float dist = targetPos.DistTo( reload->magwell );
					const float blend = clamp( 1.0f - dist / kMagazineCapture, 0.0f, 1.0f );
					targetPos += ( reload->magwell - targetPos ) * blend;
					for ( int axis = 0; axis < 3; ++axis )
						targetAng[axis] += AngleDiff( reload->insertRotation[axis], targetAng[axis] ) * blend;
					hand.pGrabController->SetVRTargetOverride( targetPos, targetAng );
				}
			}

			// Step D: Update CGrabController against world/NPC collisions & BREAK_DISTANCE
			const float breakDist = vr_grab_break_distance.GetFloat();
			if ( !hand.pGrabController->UpdateObject( &player, breakDist ) )
			{
				DetachHandProp( &player, hand, false );
				continue;
			}
		}

		// Separated Trigger +use for world interactions when not holding a weapon or prop.
		UpdateHandTriggerUse( player, hand );
	}

	SyncPlayerLocalHandData( player );
}

static void CC_EZ2VR_Holster( const CCommand &args )
{
	if ( g_pGameRules && g_pGameRules->IsMultiplayer() )
		return;
	CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() );
	if ( !pPlayer || !pPlayer->IsAlive() || pPlayer->GetVehicle() )
		return;
	CBaseCombatWeapon *pActive = pPlayer->GetActiveWeapon();
	if ( !pActive || !pActive->CanHolster() )
		return;

	s_grab.reloadWeapon = nullptr;
	s_grab.twoHandWeapon = nullptr;
	for ( int i = 0; i < 2; ++i )
	{
		pPlayer->m_VRHands[i].bSlideHeld = false;
		pPlayer->m_VRHands[i].flSlideTravel = 0.0f;
	}

	pPlayer->Weapon_SetLast( pActive );
	pActive->Holster( NULL );
	pPlayer->ClearActiveWeapon();
	pPlayer->HideViewModels();
	SyncPlayerLocalHandData( *pPlayer );
}

static ConCommand ez2vr_holster( "ez2vr_holster", CC_EZ2VR_Holster,
	"Holster the active weapon to empty VR hands." );

bool EZ2VR_ConsumeKickRequest()
{
	if ( !s_grab.vrKickPending )
		return false;
	s_grab.vrKickPending = false;
	return true;
}

bool EZ2VR_GetVRKickAim( Vector &origin, Vector &direction )
{
	if ( !s_grab.vrKickHasAim || gpGlobals->curtime > s_grab.vrKickExpireTime )
		return false;
	origin = s_grab.vrKickOrigin;
	direction = s_grab.vrKickDir;
	return true;
}

static void CC_EZ2VR_Kick( const CCommand &args )
{
	if ( g_pGameRules && g_pGameRules->IsMultiplayer() )
		return;
	CHL2_Player *pPlayer = dynamic_cast<CHL2_Player *>( UTIL_GetLocalPlayer() );
	if ( !pPlayer || !pPlayer->IsAlive() || pPlayer->IsInAVehicle() )
		return;

	s_grab.vrKickPending = true;
	s_grab.vrKickExpireTime = gpGlobals->curtime + 0.65f;
	if ( args.ArgC() >= 7 )
	{
		Vector origin( atof( args[1] ), atof( args[2] ), atof( args[3] ) );
		Vector dir( atof( args[4] ), atof( args[5] ), atof( args[6] ) );
		if ( origin.IsValid() && dir.IsValid() && VectorNormalize( dir ) > 0.01f &&
			origin.DistToSqr( pPlayer->EyePosition() ) <= Square( 96.0f ) )
		{
			s_grab.vrKickOrigin = origin;
			s_grab.vrKickDir = dir;
			s_grab.vrKickHasAim = true;
			return;
		}
	}
	s_grab.vrKickHasAim = false;
}

static ConCommand ez2vr_kick_cmd( "ez2vr_kick", CC_EZ2VR_Kick,
	"Trigger Bad Cop's Combine Kick along the VR HMD look direction." );
#endif
