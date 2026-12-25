#include "cbase.h"
#ifdef EZ2_VR
#include "vr_hands.h"
#include "vr_hud.h"
#include "vr_manager.h"
#include "vr_shared_bridge.h"
#include "vr_weapon_system.h"
#include "c_basehlplayer.h"
#include "filesystem.h"
#include "engine/ivmodelrender.h"
#include "ivrenderview.h"
#include "KeyValues.h"
#include "materialsystem/imaterial.h"
#include "model_types.h"
#include "tier2/renderutils.h"
#include "tier0/memdbgon.h"

#pragma comment( linker, "/EXPORT:EZ2VR_ReadHandsV1=_EZ2VR_ReadHandsV1" )

namespace
{
	ConVar ez2vr_render_hands( "ez2vr_render_hands", "1", FCVAR_ARCHIVE, "Render floating Combine VR hands on the tracked controllers." );
	ConVar vr_hide_hand_on_hold( "vr_hide_hand_on_hold", "1", FCVAR_ARCHIVE, "Hide the controller hand mesh while holding a physics prop." );
	ConVar vr_hide_hand_on_weapon( "vr_hide_hand_on_weapon", "0", FCVAR_ARCHIVE, "Hide the dominant hand mesh while holding a weapon (0 = visible glove holds weapon)." );
	ConVar vr_hover_highlight( "vr_hover_highlight", "1", FCVAR_ARCHIVE, "Render a rim-light/outline highlight on VR-hovered grabbable entities." );
	ConVar ez2vr_left_hand_yaw( "ez2vr_left_hand_yaw", "0", FCVAR_ARCHIVE,
		"Visual left glove yaw around the controller's local up axis.", true, -180.0f, true, 180.0f );
	ConVar ez2vr_right_hand_yaw( "ez2vr_right_hand_yaw", "0", FCVAR_ARCHIVE,
		"Visual right glove yaw around the controller's local up axis.", true, -180.0f, true, 180.0f );
	const char kFloatingHandModel[] = "models/vr_weapons/vr_hands_floating.mdl";
	const char kFallbackHandModel[] = "models/weapons/ez2/v_hands.mdl";
	constexpr unsigned kHistory = 256;
	EZ2VR_HandsV1 s_history[kHistory] = {};
	struct HandMotion
	{
		float time = -1.0f;
		Vector origin = vec3_origin;
		Vector velocity = vec3_origin;
	};
	HandMotion s_motion[2];
	bool s_fingerGrip[2] = {};
	bool s_fingerTrigger = false;

	void WristMatrix( const matrix3x4_t &controller, const Vector &wrist, int hand, matrix3x4_t &bone )
	{
		const float yaw = hand == 0 ? ez2vr_left_hand_yaw.GetFloat() : ez2vr_right_hand_yaw.GetFloat();
		matrix3x4_t calibration, grip;
		AngleMatrix( QAngle( 0, yaw, 0 ), calibration );
		ConcatTransforms( controller, calibration, grip );

		Vector forward, up;
		MatrixGetColumn( grip, 0, forward );
		MatrixGetColumn( grip, 2, up );
		// In the stock rig +Y runs toward the fingers; the thumb is +Z on L and -Z on R.
		const Vector thumbAxis = hand == 0 ? up : -up;
		MatrixSetColumn( CrossProduct( forward, thumbAxis ), 0, bone );
		MatrixSetColumn( forward, 1, bone );
		MatrixSetColumn( thumbAxis, 2, bone );
		MatrixSetColumn( wrist, 3, bone );
	}

	extern "C" int __cdecl EZ2VR_ReadHandsV1( int32_t commandNumber, uint32_t outputSize, EZ2VR_HandsV1 *output )
	{
		if ( commandNumber <= 0 || !output || outputSize != sizeof( *output ) )
			return 0;
		const EZ2VR_HandsV1 &entry = s_history[static_cast<unsigned>( commandNumber ) % kHistory];
		if ( entry.commandNumber != commandNumber )
			return 0;
		*output = entry;
		return 1;
	}

	void PublishHands( int commandNumber, const EZ2VR_InputState *input, int supportGripHand )
	{
		if ( commandNumber <= 0 )
			return;
		for ( int i = 0; i < 2; ++i )
			s_fingerGrip[i] = input && EZ2VR_GripDown( *input, i );
		s_fingerTrigger = input && ( input->buttons & EZ2VR_FIRE );
		EZ2VR_HandsV1 &entry = s_history[static_cast<unsigned>( commandNumber ) % kHistory];
		entry = {};
		const bool worldGrab = g_EZ2VRManager.IsEnabled();
		const bool physicalReload = EZ2VR_PhysicalMagazineRequested();
		if ( physicalReload || ( input && ( worldGrab || supportGripHand >= 0 ) ) )
		{
			entry.commandNumber = commandNumber;
			entry.dominantHand = EZ2VR_WeaponHand();
			if ( g_EZ2VRManager.IsEnabled() )
				entry.hands[0].flags = entry.hands[1].flags = EZ2VR_HAND_VR_SESSION;
		}
		if ( !input || !( worldGrab || physicalReload || supportGripHand >= 0 ) )
		{
			for ( HandMotion &motion : s_motion )
				motion = {};
			return;
		}

		for ( int i = 0; i < 2; ++i )
		{
			EZ2VR_HandSampleV1 &hand = entry.hands[i];
			if ( i == supportGripHand )
				hand.flags |= EZ2VR_HAND_WEAPON_SUPPORT;
			const matrix3x4_t *pose = g_EZ2VRManager.GetHandWorld( i );
			HandMotion &motion = s_motion[i];
			if ( !pose )
			{
				motion = {};
				continue;
			}
			Vector origin;
			QAngle angles;
			MatrixAngles( *pose, angles, origin );
			if ( !origin.IsValid() || !angles.IsValid() )
			{
				motion = {};
				continue;
			}
			const float now = gpGlobals->realtime;
			const float elapsed = now - motion.time;
			if ( motion.time < 0.0f || elapsed < 0.0f || elapsed >= 0.1f )
			{
				motion.origin = origin;
				motion.velocity.Init();
				motion.time = now;
			}
			else if ( elapsed > 0.001f )
			{
				const Vector sample = ( origin - motion.origin ) / elapsed;
				if ( sample.LengthSqr() <= Square( 600.0f ) )
					motion.velocity += ( sample - motion.velocity ) * clamp( elapsed * 25.0f, 0.0f, 1.0f );
				else
					motion.velocity.Init();
				motion.origin = origin;
				motion.time = now;
			}
			const bool triggerDown = ( i == HAND_LEFT ) ? ( input->leftTrigger > 0.5f ) :
				( input->rightTrigger > 0.5f || ( input->buttons & EZ2VR_FIRE ) != 0 );
			hand.flags |= EZ2VR_HAND_TRACKED | ( EZ2VR_GripDown( *input, i ) ? EZ2VR_HAND_GRIP : 0 ) |
				( worldGrab ? EZ2VR_HAND_WORLD_GRAB : 0 ) |
				( triggerDown ? EZ2VR_HAND_TRIGGER : 0 );
			for ( int axis = 0; axis < 3; ++axis )
			{
				hand.origin[axis] = origin[axis];
				hand.angles[axis] = angles[axis];
				hand.velocity[axis] = motion.velocity[axis];
			}
		}
	}

	// Pure floating Combine tactical hands (zero shoulder / elbow IK!)
	class CTrackedArms : public C_BaseAnimating
	{
	public:
		bool SetPoses( const Vector &head, const matrix3x4_t &left, const matrix3x4_t &right,
			int weaponHand, bool hasDomFingers, const float domFingers[5],
			int supportHand, float supportCurl,
			int gestureHand, EZ2VR_SquadGesture_t gestureKind, float gestureElapsed,
			bool hideLeft, bool hideRight )
		{
			if ( m_frame == gpGlobals->framecount )
				return m_valid;
			m_frame = gpGlobals->framecount;
			m_valid = false;
			m_hideHand[0] = hideLeft;
			m_hideHand[1] = hideRight;
			m_headOrigin = head;
			CStudioHdr *studio = GetModelPtr();
			if ( !studio )
				return false;

			static const char *const handNames[2] = { "ValveBiped.Bip01_L_Hand", "ValveBiped.Bip01_R_Hand" };
			if ( !m_rigReady )
			{
				for ( int hand = 0; hand < 2; ++hand )
				{
					m_handBone[hand] = LookupBone( handNames[hand] );
					if ( m_handBone[hand] < 0 )
						return false;
					// digit 0 = Finger0 (thumb), digits 1..4 = Finger1..Finger4 (index..pinky)
					for ( int digit = 0; digit < 5; ++digit )
					{
						for ( int segment = 0; segment < 3; ++segment )
						{
							char name[40];
							if ( segment == 0 )
								V_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%c_Finger%d", hand == 0 ? 'L' : 'R', digit );
							else
								V_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%c_Finger%d%d", hand == 0 ? 'L' : 'R', digit, segment );
							m_fingerBone[hand][digit][segment] = LookupBone( name );
						}
					}
				}
				const int numBones = MIN( studio->numbones(), MAXSTUDIOBONES );
				for ( int b = 0; b < MAXSTUDIOBONES; ++b )
				{
					m_boneSide[b] = -1;
					m_collapseArmBone[b] = false;
				}
				for ( int b = 0; b < numBones; ++b )
				{
					int side = -1;
					for ( int cur = b; cur >= 0; cur = studio->boneParent( cur ) )
					{
						if ( cur == m_handBone[0] ) { side = 0; break; }
						if ( cur == m_handBone[1] ) { side = 1; break; }
					}
					const char *boneName = studio->pBone( b )->pszName();
					if ( boneName && ( Q_stristr( boneName, "UpperArm" ) || Q_stristr( boneName, "Forearm" ) ) )
						m_collapseArmBone[b] = true;
					if ( side < 0 && boneName )
					{
						if ( Q_stristr( boneName, "_L_" ) || Q_stristr( boneName, "Left" ) )
							side = 0;
						else if ( Q_stristr( boneName, "_R_" ) || Q_stristr( boneName, "Right" ) )
							side = 1;
					}
					m_boneSide[b] = side;
				}
				m_rigReady = true;
			}

			const matrix3x4_t *const poses[] = { &left, &right };
			const float step = MAX( 0.0f, gpGlobals->frametime ) * 260.0f;
			for ( int hand = 0; hand < 2; ++hand )
			{
				const bool isGesture = ( hand == gestureHand && gestureKind != EZ2VR_GESTURE_NONE );
				const bool isSupport = ( hand == supportHand && !isGesture );
				const bool gripping = s_fingerGrip[hand] || isSupport;

				float targetFlex[5];
				if ( isGesture && ( gestureKind == EZ2VR_GESTURE_POINT || gestureKind == EZ2VR_GESTURE_SEND_THRUST ) )
				{
					// Crisp Combine tactical finger-point: index straight, middle/ring/pinky curled tight, thumb tucked
					targetFlex[0] = -8.0f;
					targetFlex[1] = 16.0f;
					targetFlex[2] = -23.0f;
					targetFlex[3] = -26.0f;
					targetFlex[4] = -27.0f;
				}
				else if ( isGesture && gestureKind == EZ2VR_GESTURE_RECALL_WAVE )
				{
					// Animated "Rally / Follow Me!" beckoning finger wave
					targetFlex[0] = 6.0f;
					for ( int d = 1; d < 5; ++d )
						targetFlex[d] = -2.0f + 17.0f * sinf( gestureElapsed * 12.5f - static_cast<float>( d - 1 ) * 0.28f );
				}
				else if ( isSupport )
				{
					// Weapon-specific two-handed foregrip wrap curl
					targetFlex[0] = supportCurl * 0.55f;
					targetFlex[1] = supportCurl * 0.85f;
					targetFlex[2] = supportCurl;
					targetFlex[3] = supportCurl * 1.05f;
					targetFlex[4] = supportCurl * 1.08f;
				}
				else if ( hand == weaponHand )
				{
					// Weapon-specific 5-finger dominant grip (pistol trigger vs baton fist vs grenade clutch vs SLAM hold!)
					if ( hasDomFingers && domFingers )
					{
						for ( int d = 0; d < 5; ++d )
							targetFlex[d] = domFingers[d];
					}
					else
					{
						targetFlex[0] = -10.0f;
						targetFlex[1] = s_fingerTrigger ? -14.0f : 6.0f;
						targetFlex[2] = -15.0f;
						targetFlex[3] = -16.5f;
						targetFlex[4] = -17.5f;
					}
				}
				else
				{
					const float baseFlex = gripping ? -9.0f : 13.0f;
					targetFlex[0] = gripping ? -4.0f : 8.0f;
					targetFlex[1] = baseFlex;
					targetFlex[2] = baseFlex;
					targetFlex[3] = baseFlex;
					targetFlex[4] = baseFlex;
				}
				for ( int d = 0; d < 5; ++d )
					m_digitFlex[hand][d] = Approach( targetFlex[d], m_digitFlex[hand][d], step );

				matrix3x4_t handPose;
				MatrixCopy( *poses[hand], handPose );

				// Apply animated tactical wrist motion for Squad Command gestures
				if ( isGesture )
				{
					const float mirror = ( hand == 0 ) ? 1.0f : -1.0f;
					matrix3x4_t gestureLocal;
					if ( gestureKind == EZ2VR_GESTURE_SEND_THRUST )
					{
						const float t = clamp( gestureElapsed / 0.42f, 0.0f, 1.0f );
						const float thrust = sinf( powf( t, 0.65f ) * M_PI_F );
						AngleMatrix( QAngle( 14.0f * thrust, 0.0f, 14.0f * mirror ),
							Vector( 0.35f + 2.4f * thrust, 0.0f, -0.35f * thrust ), gestureLocal );
					}
					else if ( gestureKind == EZ2VR_GESTURE_POINT )
					{
						AngleMatrix( QAngle( 0.0f, 0.0f, 14.0f * mirror ),
							Vector( 0.35f, 0.0f, 0.0f ), gestureLocal );
					}
					else // EZ2VR_GESTURE_RECALL_WAVE
					{
						const float wave = sinf( gestureElapsed * 12.5f );
						const float pullBack = -1.1f * ( 0.5f - 0.5f * wave );
						AngleMatrix( QAngle( -16.0f + 16.0f * wave, -22.0f * mirror, -52.0f * mirror ),
							Vector( pullBack, 0.0f, 0.5f * ( 0.5f + 0.5f * wave ) ), gestureLocal );
					}
					matrix3x4_t animatedPose;
					ConcatTransforms( handPose, gestureLocal, animatedPose );
					MatrixCopy( animatedPose, handPose );
				}

				Vector palmOrigin, palmForward, palmUp;
				MatrixGetColumn( handPose, 3, palmOrigin );
				MatrixGetColumn( handPose, 0, palmForward );
				MatrixGetColumn( handPose, 2, palmUp );
				// Allow close-up aiming right next to the HMD without vanishing!
				if ( !palmOrigin.IsValid() || !palmForward.IsValid() || !palmUp.IsValid() ||
					head.DistToSqr( palmOrigin ) > Square( 84.0f ) )
					return false;

				const float yaw = hand == 0 ? ez2vr_left_hand_yaw.GetFloat() : ez2vr_right_hand_yaw.GetFloat();
				matrix3x4_t calibration, calibratedGrip;
				AngleMatrix( QAngle( 0, yaw, 0 ), calibration );
				ConcatTransforms( handPose, calibration, calibratedGrip );
				Vector gripForward;
				MatrixGetColumn( calibratedGrip, 0, gripForward );
				// Place palm center directly at the controller grip (wrist sits 2.85 in rearward).
				const Vector wrist = palmOrigin - gripForward * 2.85f;
				WristMatrix( handPose, wrist, hand, m_handWorld[hand] );
			}
			SetAbsOrigin( head );
			InvalidateBoneCache();
			m_valid = true;
			return true;
		}

		void GetRenderBounds( Vector &mins, Vector &maxs ) override
		{
			mins.Init( -84, -84, -84 );
			maxs.Init( 84, 84, 84 );
		}

		void BuildTransformations( CStudioHdr *studio, Vector *, Quaternion *, const matrix3x4_t &root,
			int, CBoneBitList & ) override
		{
			matrix3x4_t *bones = m_BoneAccessor.GetBoneArrayForWrite();
			for ( int i = 0; i < studio->numbones(); ++i )
			{
				const int parent = studio->boneParent( i );
				const mstudiobone_t *bone = studio->pBone( i );
				const matrix3x4_t &parentWorld = parent >= 0 && parent < i ? bones[parent] : root;
				matrix3x4_t rest;
				QuaternionMatrix( bone->quat, bone->pos, rest );
				for ( int hand = 0; hand < 2; ++hand )
				{
					for ( int digit = 0; digit < 5; ++digit )
					{
						for ( int segment = 0; segment < 3; ++segment )
						{
							if ( i == m_fingerBone[hand][digit][segment] )
							{
								const float flex = m_digitFlex[hand][digit];
								const float segScale = ( segment == 2 ) ? 0.55f : 1.0f;
								matrix3x4_t bend, posed;
								if ( digit == 0 )
									AngleMatrix( QAngle( flex * 0.35f * segScale, flex * 0.65f * segScale, 0.0f ), bend );
								else
									AngleMatrix( QAngle( 0.0f, flex * segScale, 0.0f ), bend );
								ConcatTransforms( rest, bend, posed );
								MatrixCopy( posed, rest );
							}
						}
					}
				}
				ConcatTransforms( parentWorld, rest, bones[i] );
				for ( int hand = 0; hand < 2; ++hand )
					if ( i == m_handBone[hand] )
						MatrixCopy( m_handWorld[hand], bones[i] );

				bool finite = true;
				for ( int row = 0; row < 3; ++row )
					for ( int col = 0; col < 4; ++col )
						finite &= IsFinite( bones[i][row][col] );
				if ( !finite )
					MatrixCopy( parentWorld, bones[i] );

				const bool hidden = ( i < MAXSTUDIOBONES ) && ( m_collapseArmBone[i] ||
					( m_boneSide[i] >= 0 && m_hideHand[m_boneSide[i]] ) );
				if ( hidden )
				{
					memset( bones[i].Base(), 0, sizeof( matrix3x4_t ) );
					MatrixSetColumn( m_headOrigin, 3, bones[i] );
				}
			}
		}

	private:
		DECLARE_CLASS( CTrackedArms, C_BaseAnimating );
		int m_handBone[2] = { -1, -1 };
		int m_fingerBone[2][5][3];
		int m_boneSide[MAXSTUDIOBONES];
		bool m_collapseArmBone[MAXSTUDIOBONES];
		bool m_hideHand[2] = { false, false };
		Vector m_headOrigin = vec3_origin;
		float m_digitFlex[2][5] = {};
		matrix3x4_t m_handWorld[2];
		int m_frame = -1;
		bool m_valid = false;
		bool m_rigReady = false;
	};

	CHandle<CTrackedArms> s_arms;
	CRefCountedModelIndex s_dynamicModel;
	CMaterialReference s_hoverStudioMat;
	CMaterialReference s_hoverBrushMat;
	bool s_warnedLoad = false;
	int s_loadRetryFrames = 0;
	bool s_warnedRig = false;
	CHandle<C_BaseEntity> s_prevHovered[2];

	// 3D Combine Boot VR Kick visual entity (uses EZ2's authentic v_kick.mdl)
	struct VRKickVisualState
	{
		bool active = false;
		bool impactHapticSent = false;
		float startTime = -10.0f;
		float yaw = 0.0f;
		float pitch = 0.0f;
		CHandle<C_BaseAnimating> entity;
		CRefCountedModelIndex modelIndex;

		void Release()
		{
			if ( C_BaseAnimating *ent = entity.Get() )
				ent->Release();
			entity = nullptr;
			modelIndex.Set( -1 );
			active = false;
			impactHapticSent = false;
		}
	};
	VRKickVisualState s_kickVisual;

	void DrawVRKickBoot()
	{
		if ( !s_kickVisual.active )
			return;
		constexpr float kKickVisualDuration = 0.58f;
		const float elapsed = gpGlobals->realtime - s_kickVisual.startTime;
		if ( elapsed < 0.0f || elapsed >= kKickVisualDuration )
		{
			s_kickVisual.active = false;
			return;
		}

		// Fire meaty impact haptic right when the Combine boot reaches peak extension
		if ( !s_kickVisual.impactHapticSent && elapsed >= 0.16f )
		{
			s_kickVisual.impactHapticSent = true;
			g_EZ2VRManager.TriggerHaptic( 0, 0.07f, 80.0f, 0.65f );
			g_EZ2VRManager.TriggerHaptic( 1, 0.07f, 80.0f, 0.65f );
		}

		const char *kickModelPath = "models/weapons/ez2/v_kick.mdl";
		if ( !filesystem->FileExists( kickModelPath, "GAME" ) )
			return;

		int idx = s_kickVisual.modelIndex.Get();
		if ( idx == -1 )
		{
			idx = modelinfo->GetModelIndex( kickModelPath );
			if ( idx == -1 )
				idx = modelinfo->RegisterDynamicModel( kickModelPath, true );
			s_kickVisual.modelIndex.Set( idx );
		}
		if ( idx == -1 || ( IsDynamicModelIndex( idx ) && modelinfo->IsDynamicModelLoading( idx ) ) )
			return;

		MDLCACHE_CRITICAL_SECTION();
		C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
		const model_t *mdl = modelinfo->GetModel( idx );
		if ( !mdl || !modelinfo->GetStudiomodel( mdl ) )
			return;

		C_BaseAnimating *boot = s_kickVisual.entity.Get();
		if ( !boot )
		{
			boot = new C_BaseAnimating;
			if ( !boot->InitializeAsClientEntityByIndex( idx, RENDER_GROUP_OTHER ) )
			{
				boot->Release();
				return;
			}
			boot->AddEffects( EF_NODRAW );
			boot->DontRecordInTools();
			s_kickVisual.entity = boot;
		}

		int kickSeq = boot->LookupSequence( "kick" );
		if ( kickSeq < 0 )
			kickSeq = boot->SelectWeightedSequence( ACT_VM_PRIMARYATTACK );
		if ( kickSeq < 0 )
			kickSeq = 0;
		if ( boot->GetSequence() != kickSeq )
			boot->SetSequence( kickSeq );

		const float cycle = clamp( elapsed / kKickVisualDuration, 0.0f, 0.99f );
		boot->SetCycle( cycle );

		const Vector &head = g_EZ2VRManager.GetHeadOrigin();
		const QAngle bootAng( s_kickVisual.pitch, s_kickVisual.yaw, 0.0f );
		Vector fwd;
		AngleVectors( bootAng, &fwd );
		// Anchor slightly below eye height so the boot sweeps cleanly in front of the player's lower torso
		boot->SetAbsOrigin( head - Vector( 0.0f, 0.0f, 10.0f ) + fwd * 2.0f );
		boot->SetAbsAngles( bootAng );
		boot->InvalidateBoneCache();
		boot->DrawModel( STUDIO_RENDER );
	}

	bool IsPriorityPickupClientEntity( C_BaseEntity *pEnt )
	{
		if ( !pEnt )
			return false;
		if ( dynamic_cast<C_BaseCombatWeapon *>( pEnt ) != nullptr )
			return true;
		const char *cls = pEnt->GetClassname();
		if ( cls && ( !Q_strnicmp( cls, "item_ammo_", 10 ) || !Q_strnicmp( cls, "item_box_", 9 ) ||
			!Q_strnicmp( cls, "item_rpg_round", 14 ) || !Q_strnicmp( cls, "item_ar2_", 9 ) ||
			!Q_strnicmp( cls, "item_health", 11 ) || !Q_strnicmp( cls, "item_battery", 12 ) ||
			!Q_strnicmp( cls, "prop_vr_magazine", 16 ) ) )
		{
			return true;
		}
		return false;
	}

	void DrawMagnetTargetReticle( const Vector &handPos, const Vector &targetCenter, bool isPriority, float pulse )
	{
		const Color beamCol = isPriority
			? Color( 255, 110, 48, 200 )
			: Color( 255, 48, 42, 165 );
		const Color reticleCol = isPriority
			? Color( 255, 210, 110, 255 )
			: Color( 255, 130, 116, 235 );

		// Subtle segmented holographic tether from palm to hovered ground item
		Vector dir = targetCenter - handPos;
		const float dist = VectorNormalize( dir );
		if ( dist > 16.0f )
		{
			constexpr int kDashes = 7;
			const float startOff = 3.5f;
			const float span = MAX( 1.0f, dist - startOff - 3.0f );
			const float seg = span / static_cast<float>( kDashes );
			for ( int d = 0; d < kDashes; ++d )
			{
				const float s0 = startOff + d * seg;
				const float s1 = s0 + seg * 0.55f;
				RenderLine( handPos + dir * s0, handPos + dir * s1, beamCol, true );
			}
		}

		// Crisp pulsing 3D diamond reticle around the locked pickup center
		Vector toHead = g_EZ2VRManager.GetHeadOrigin() - targetCenter;
		if ( VectorNormalize( toHead ) < 0.01f )
			toHead.Init( 1, 0, 0 );
		Vector right = CrossProduct( Vector( 0, 0, 1 ), toHead );
		if ( VectorNormalize( right ) < 0.01f )
			right.Init( 1, 0, 0 );
		const Vector up = CrossProduct( toHead, right );
		const float r = ( isPriority ? 3.8f : 3.0f ) * ( 0.90f + 0.14f * pulse );
		const Vector pTop = targetCenter + up * r;
		const Vector pBot = targetCenter - up * r;
		const Vector pL = targetCenter - right * r;
		const Vector pR = targetCenter + right * r;
		RenderLine( pTop, pR, reticleCol, true );
		RenderLine( pR, pBot, reticleCol, true );
		RenderLine( pBot, pL, reticleCol, true );
		RenderLine( pL, pTop, reticleCol, true );
	}

	void EnsureHoverMaterials()
	{
		if ( !s_hoverStudioMat.IsValid() )
		{
			KeyValues *kv = new KeyValues( "VertexLitGeneric" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$model", 1 );
			kv->SetInt( "$additive", 1 );
			kv->SetString( "$color2", "[0.95 0.20 0.16]" );
			kv->SetInt( "$selfillum", 1 );
			kv->SetString( "$selfillumtint", "[0.70 0.14 0.12]" );
			kv->SetInt( "$phong", 1 );
			kv->SetFloat( "$phongexponent", 3.0f );
			kv->SetFloat( "$phongboost", 0.9f );
			kv->SetInt( "$rimlight", 1 );
			kv->SetFloat( "$rimlightexponent", 1.4f );
			kv->SetFloat( "$rimlightboost", 5.0f );
			IMaterial *mat = materials->CreateMaterial( "__ez2vr_hover_rim_studio", kv );
			s_hoverStudioMat.Init( mat );
		}
		if ( !s_hoverBrushMat.IsValid() )
		{
			KeyValues *kv = new KeyValues( "UnlitGeneric" );
			kv->SetString( "$basetexture", "vgui/white" );
			kv->SetInt( "$additive", 1 );
			kv->SetString( "$color", "[1.00 0.24 0.20]" );
			kv->SetFloat( "$alpha", 0.30f );
			IMaterial *mat = materials->CreateMaterial( "__ez2vr_hover_rim_brush", kv );
			s_hoverBrushMat.Init( mat );
		}
	}
}

bool EZ2VR_GripDown( const EZ2VR_InputState &input, int hand )
{
	return ( input.buttons & ( hand == 0 ? EZ2VR_KICK_RESERVE : EZ2VR_USE ) ) != 0;
}

bool EZ2VR_IsHandMeshHidden( int hand )
{
	if ( hand < 0 || hand > 1 )
		return false;
	C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
	if ( !player )
		return false;
	if ( C_BaseHLPlayer *pHL2 = dynamic_cast<C_BaseHLPlayer *>( player ) )
	{
		const int state = ( hand == HAND_LEFT ) ? pHL2->m_HL2Local.m_iVRHandStateLeft : pHL2->m_HL2Local.m_iVRHandStateRight;
		if ( state == HAND_HOLDING_PROP && vr_hide_hand_on_hold.GetBool() )
			return true;
		if ( state == HAND_HOLDING_WEAPON && vr_hide_hand_on_weapon.GetBool() )
			return true;
	}
	if ( vr_hide_hand_on_weapon.GetBool() &&
		EZ2VR_ReplacesWeaponViewModel( player->GetActiveWeapon() ) && hand == EZ2VR_WeaponHand() )
		return true;
	return false;
}

void EZ2VR_PublishHands( int commandNumber, const EZ2VR_InputState *input, int supportGripHand )
{
	PublishHands( commandNumber, input, supportGripHand );
}

void EZ2VR_TriggerKickVisual()
{
	s_kickVisual.active = true;
	s_kickVisual.impactHapticSent = false;
	s_kickVisual.startTime = gpGlobals->realtime;
	const QAngle &headAng = g_EZ2VRManager.GetHeadAngles();
	s_kickVisual.yaw = headAng.y;
	s_kickVisual.pitch = clamp( headAng.x * 0.45f, -15.0f, 25.0f );
}

void EZ2VR_DrawHands()
{
	C_BasePlayer *player = C_BasePlayer::GetLocalPlayer();
	if ( !ez2vr_render_hands.GetBool() || !player || !player->IsAlive() ||
		!player->InFirstPersonView() || player->GetVehicle() || engine->IsLevelMainMenuBackground() ||
		render->GetViewEntity() != player->entindex() )
		return;

	DrawVRKickBoot();

	const matrix3x4_t *left = g_EZ2VRManager.GetHandWorld( 0 );
	const matrix3x4_t *right = g_EZ2VRManager.GetHandWorld( 1 );
	if ( !left || !right )
		return;
	matrix3x4_t supportPose, dominantGrip, activeWeaponGrip;
	float supportCurl = -9.0f;
	float domFingers[5] = {};
	bool hasDomFingers = false;
	const int supportHand = EZ2VR_GetWeaponSupportMatrix( supportPose, dominantGrip, supportCurl, domFingers, s_fingerTrigger );
	int gestureHand = -1;
	EZ2VR_SquadGesture_t gestureKind = EZ2VR_GESTURE_NONE;
	float gestureElapsed = 0.0f;
	EZ2VR_GetSquadGesture( gestureHand, gestureKind, gestureElapsed );

	const int wHand = EZ2VR_ReplacesWeaponViewModel( player->GetActiveWeapon() ) ? EZ2VR_WeaponHand() : -1;
	if ( supportHand >= 0 && supportHand != gestureHand )
	{
		hasDomFingers = true;
		left = supportHand == 0 ? &supportPose : &dominantGrip;
		right = supportHand == 1 ? &supportPose : &dominantGrip;
	}
	else
	{
		if ( wHand >= 0 && EZ2VR_GetWeaponGripMatrix( activeWeaponGrip, domFingers, s_fingerTrigger ) )
		{
			hasDomFingers = true;
			if ( wHand == 0 )
				left = &activeWeaponGrip;
			else
				right = &activeWeaponGrip;
		}
		if ( supportHand < 0 )
		{
			Vector supportAnchor;
			const int ventHand = EZ2VR_GetPulseVentAnchor( supportAnchor );
			if ( ventHand >= 0 && ventHand != gestureHand )
			{
				MatrixCopy( ventHand == 0 ? *left : *right, supportPose );
				MatrixSetColumn( supportAnchor, 3, supportPose );
				if ( ventHand == 0 )
					left = &supportPose;
				else
					right = &supportPose;
			}
		}
	}

	MDLCACHE_CRITICAL_SECTION();
	C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );
	CTrackedArms *arms = s_arms.Get();
	if ( !arms )
	{
		if ( s_warnedLoad )
			return;
		const char *handModelPath = filesystem->FileExists( kFloatingHandModel, "GAME" ) ? kFloatingHandModel : kFallbackHandModel;
		int index = modelinfo->GetModelIndex( handModelPath );
		if ( index == -1 )
		{
			if ( s_dynamicModel.Get() == -1 )
				s_dynamicModel.Set( modelinfo->RegisterDynamicModel( handModelPath, true ) );
			index = s_dynamicModel.Get();
		}
		if ( IsDynamicModelIndex( index ) && modelinfo->IsDynamicModelLoading( index ) )
			return;

		arms = new CTrackedArms;
		if ( index == -1 || !arms->InitializeAsClientEntityByIndex( index, RENDER_GROUP_OTHER ) )
		{
			arms->Release();
			if ( ++s_loadRetryFrames < 180 )
				return;
			Warning( "[EZ2VR] Could not load floating hands model '%s'.\n", handModelPath );
			s_warnedLoad = true;
			return;
		}
		s_loadRetryFrames = 0;
		arms->AddEffects( EF_NODRAW );
		arms->DontRecordInTools();
		s_arms = arms;
	}
	const int weaponHand = EZ2VR_ReplacesWeaponViewModel( player->GetActiveWeapon() ) ? EZ2VR_WeaponHand() : -1;
	const bool hideLeft = EZ2VR_IsHandMeshHidden( HAND_LEFT );
	const bool hideRight = EZ2VR_IsHandMeshHidden( HAND_RIGHT );
	if ( hideLeft && hideRight )
		return;
	if ( arms->SetPoses( g_EZ2VRManager.GetHeadOrigin(), *left, *right,
		weaponHand, hasDomFingers, domFingers,
		supportHand, supportCurl,
		gestureHand, gestureKind, gestureElapsed,
		hideLeft, hideRight ) )
		arms->DrawModel( STUDIO_RENDER );
	else if ( !s_warnedRig )
	{
		DevWarning( "[EZ2VR] Floating hands skipped a frame with an invalid rig or pose.\n" );
		s_warnedRig = true;
	}
}

void EZ2VR_DrawHoverHighlights()
{
	if ( !vr_hover_highlight.GetBool() || engine->IsLevelMainMenuBackground() )
		return;

	C_BaseHLPlayer *pHL2 = dynamic_cast<C_BaseHLPlayer *>( C_BasePlayer::GetLocalPlayer() );
	if ( !pHL2 || !pHL2->IsAlive() )
		return;

	C_BaseEntity *hovered[2] =
	{
		pHL2->m_HL2Local.m_hVRHoveredLeft.Get(),
		pHL2->m_HL2Local.m_hVRHoveredRight.Get()
	};

	// Subtle Alyx-style tactile lock-on tick when a hand locks onto a new pickupable entity
	for ( int i = 0; i < 2; ++i )
	{
		if ( hovered[i] != s_prevHovered[i].Get() )
		{
			s_prevHovered[i] = hovered[i];
			if ( hovered[i] )
			{
				const bool priority = IsPriorityPickupClientEntity( hovered[i] );
				g_EZ2VRManager.TriggerHaptic( i, 0.018f, priority ? 175.0f : 135.0f, priority ? 0.28f : 0.18f );
			}
		}
	}

	if ( !hovered[0] && !hovered[1] )
		return;

	const float pulse = 0.78f + 0.22f * sinf( gpGlobals->curtime * 6.0f );

	// Draw distance magnet tether & diamond target reticle for any hovered item beyond touch reach
	for ( int i = 0; i < 2; ++i )
	{
		C_BaseEntity *pEnt = hovered[i];
		if ( !pEnt || pEnt->IsDormant() || !pEnt->ShouldDraw() )
			continue;
		if ( const matrix3x4_t *handPose = g_EZ2VRManager.GetHandWorld( i ) )
		{
			Vector handPos;
			MatrixGetColumn( *handPose, 3, handPos );
			const Vector center = pEnt->WorldSpaceCenter();
			if ( handPos.IsValid() && center.IsValid() && handPos.DistToSqr( center ) > Square( 15.0f ) )
			{
				DrawMagnetTargetReticle( handPos, center, IsPriorityPickupClientEntity( pEnt ), pulse );
			}
		}
	}

	if ( hovered[1] == hovered[0] )
		hovered[1] = nullptr;

	EnsureHoverMaterials();
	if ( !s_hoverStudioMat.IsValid() && !s_hoverBrushMat.IsValid() )
		return;

	MDLCACHE_CRITICAL_SECTION();
	C_BaseAnimating::AutoAllowBoneAccess boneAccess( true, false );

	float savedColor[3] = { 1.0f, 1.0f, 1.0f };
	render->GetColorModulation( savedColor );
	const float savedBlend = render->GetBlend();

	for ( int i = 0; i < 2; ++i )
	{
		C_BaseEntity *pEnt = hovered[i];
		if ( !pEnt || pEnt->IsDormant() || !pEnt->ShouldDraw() )
			continue;
		const model_t *pModel = pEnt->GetModel();
		if ( !pModel )
			continue;

		const bool isPriority = IsPriorityPickupClientEntity( pEnt );
		const float highlightColor[3] =
		{
			1.0f * pulse,
			( isPriority ? 0.42f : 0.24f ) * pulse,
			( isPriority ? 0.16f : 0.20f ) * pulse
		};
		const bool isStudio = ( modelinfo->GetModelType( pModel ) == mod_studio );
		IMaterial *pMat = isStudio ? static_cast<IMaterial *>( s_hoverStudioMat ) : static_cast<IMaterial *>( s_hoverBrushMat );
		if ( !pMat )
			continue;

		render->SetColorModulation( highlightColor );
		render->SetBlend( isStudio ? ( ( isPriority ? 0.52f : 0.42f ) * pulse ) : ( 0.28f * pulse ) );
		modelrender->ForcedMaterialOverride( pMat );
		pEnt->DrawModel( STUDIO_RENDER );
		modelrender->ForcedMaterialOverride( nullptr );
	}

	render->SetBlend( savedBlend );
	render->SetColorModulation( savedColor );
}

void EZ2VR_ReleaseHands()
{
	if ( CTrackedArms *arms = s_arms.Get() )
		arms->Release();
	s_arms = nullptr;
	s_dynamicModel.Set( -1 );
	s_kickVisual.Release();
	s_prevHovered[0] = nullptr;
	s_prevHovered[1] = nullptr;
	s_hoverStudioMat.Shutdown();
	s_hoverBrushMat.Shutdown();
	s_warnedLoad = s_warnedRig = false;
	s_loadRetryFrames = 0;
	s_fingerGrip[0] = s_fingerGrip[1] = s_fingerTrigger = false;
	memset( s_history, 0, sizeof( s_history ) );
	for ( HandMotion &motion : s_motion )
		motion = {};
}
#endif
