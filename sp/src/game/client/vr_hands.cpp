#include "cbase.h"

#ifdef EZ2_VR

#include "vr_hands.h"
#include "vr_manager.h"
#include "filesystem.h"
#include "igamesystem.h"
#include "model_types.h"
#include "studio.h"
#include "bone_setup.h"
#include "tier2/renderutils.h"
#include "tier0/memdbgon.h"

namespace
{
const char kHandsModel[] = "models/vr_weapons/vr_hands.mdl";
const float kInchesPerMeter = 39.3701f;

ConVar ez2vr_arms_enabled( "ez2vr_arms_enabled", "1", FCVAR_ARCHIVE,
	"Draw tracked VR arms and hands." );
ConVar ez2vr_arms_scale( "ez2vr_arms_scale", "1.0", FCVAR_ARCHIVE,
	"Scale VR arms and hands after converting model units to Source inches.", true, 0.5f, true, 2.0f );
ConVar ez2vr_shoulder_down( "ez2vr_shoulder_down", "8.0", FCVAR_ARCHIVE,
	"VR shoulder height below the HMD in inches.", true, 0.0f, true, 24.0f );
ConVar ez2vr_shoulder_width( "ez2vr_shoulder_width", "7.5", FCVAR_ARCHIVE,
	"VR shoulder half-width from the spine in inches.", true, 2.0f, true, 20.0f );
ConVar ez2vr_shoulder_back( "ez2vr_shoulder_back", "2.5", FCVAR_ARCHIVE,
	"VR shoulder offset behind the HMD in inches.", true, 0.0f, true, 12.0f );
ConVar ez2vr_hand_offset_x( "ez2vr_hand_offset_x", "0.0", FCVAR_ARCHIVE,
	"Symmetric local controller-to-glove-grip X offset in inches.", true, -12.0f, true, 12.0f );
ConVar ez2vr_hand_offset_y( "ez2vr_hand_offset_y", "0.0", FCVAR_ARCHIVE,
	"Anatomical controller-to-glove-grip Y offset in inches (mirrored on the right).", true, -12.0f, true, 12.0f );
ConVar ez2vr_hand_offset_z( "ez2vr_hand_offset_z", "0.0", FCVAR_ARCHIVE,
	"Symmetric local controller-to-glove-grip Z offset in inches.", true, -12.0f, true, 12.0f );
ConVar ez2vr_hand_rot_p( "ez2vr_hand_rot_p", "-8.0", FCVAR_ARCHIVE,
	"Symmetric controller-to-wrist pitch alignment in degrees.", true, -180.0f, true, 180.0f );
ConVar ez2vr_hand_rot_y( "ez2vr_hand_rot_y", "0.0", FCVAR_ARCHIVE,
	"Anatomical controller-to-wrist yaw in degrees (mirrored on the right).", true, -180.0f, true, 180.0f );
ConVar ez2vr_hand_rot_r( "ez2vr_hand_rot_r", "0.0", FCVAR_ARCHIVE,
	"Anatomical controller-to-wrist roll in degrees (mirrored on the right).", true, -180.0f, true, 180.0f );
ConVar ez2vr_arms_debug( "ez2vr_arms_debug", "0", FCVAR_ARCHIVE,
	"Draw VR shoulder, elbow, wrist, and glove-grip axis diagnostics." );

Vector MatrixOrigin( const matrix3x4_t& matrix )
{
	return Vector( matrix[0][3], matrix[1][3], matrix[2][3] );
}

void SetMatrixOrigin( matrix3x4_t& matrix, const Vector& origin )
{
	matrix[0][3] = origin.x;
	matrix[1][3] = origin.y;
	matrix[2][3] = origin.z;
}

Vector BasisAxis( const matrix3x4_t& matrix, int column )
{
	return Vector( matrix[0][column], matrix[1][column], matrix[2][column] );
}

Vector RejectFromAxis( const Vector& vector, const Vector& unitAxis )
{
	return vector - unitAxis * DotProduct( vector, unitAxis );
}

bool HasHumanProportions( float upper, float forearm, float hand, float unitScale )
{
	return upper * unitScale >= 4.0f && upper * unitScale <= 18.0f
		&& forearm * unitScale >= 4.0f && forearm * unitScale <= 18.0f
		&& hand * unitScale >= 2.0f && hand * unitScale <= 12.0f;
}

float ClampFloat( float value, float minimum, float maximum )
{
	return value < minimum ? minimum : value > maximum ? maximum : value;
}

bool BuildBasis( const Vector& direction, const Vector& secondary, matrix3x4_t& basis )
{
	Vector x = direction;
	if ( VectorNormalize( x ) < 0.0001f )
		return false;

	Vector y = RejectFromAxis( secondary, x );
	if ( VectorNormalize( y ) < 0.0001f )
	{
		const Vector fallback = fabsf( x.z ) < 0.9f ? Vector( 0.0f, 0.0f, 1.0f ) : Vector( 0.0f, 1.0f, 0.0f );
		y = RejectFromAxis( fallback, x );
		if ( VectorNormalize( y ) < 0.0001f )
			return false;
	}

	Vector z = CrossProduct( x, y );
	if ( VectorNormalize( z ) < 0.0001f )
		return false;
	y = CrossProduct( z, x );
	VectorNormalize( y );

	for ( int row = 0; row < 3; ++row )
	{
		basis[row][0] = x[row];
		basis[row][1] = y[row];
		basis[row][2] = z[row];
		basis[row][3] = 0.0f;
	}
	return true;
}

bool CalibrateArmBone( const matrix3x4_t& modelToBone, const Vector& direction,
	const Vector& bend, matrix3x4_t& boneToFrame )
{
	Vector localDirection, localBend;
	VectorRotate( direction, modelToBone, localDirection );
	VectorRotate( bend, modelToBone, localBend );
	matrix3x4_t frameToBone;
	if ( !BuildBasis( localDirection, localBend, frameToBone ) )
		return false;
	MatrixInvert( frameToBone, boneToFrame );
	return true;
}

void ApplyWristTwist( const matrix3x4_t& handToForearm, const matrix3x4_t& wristRotation,
	const Vector& forearmAxis, matrix3x4_t& forearmRotation )
{
	matrix3x4_t predictedWrist, worldToPredictedWrist, delta;
	ConcatTransforms( forearmRotation, handToForearm, predictedWrist );
	MatrixInvert( predictedWrist, worldToPredictedWrist );
	ConcatTransforms( wristRotation, worldToPredictedWrist, delta );
	Quaternion wristDelta;
	MatrixQuaternion( delta, wristDelta );

	// Bias the sleeve toward the wrist without copying its full roll into elbow skin weights.
	const float axial = DotProduct( forearmAxis, Vector( wristDelta.x, wristDelta.y, wristDelta.z ) );
	const float w = wristDelta.w;
	const float angle = 28.0f * ( 2.0f * axial * w ) / ( w * w + axial * axial + 0.04f );
	matrix3x4_t worldTwist;
	MatrixBuildRotationAboutAxis( forearmAxis, angle, worldTwist );
	ConcatTransforms( worldTwist, forearmRotation, forearmRotation );
}

class VRHandsSystem final : public CAutoGameSystemPerFrame
{
public:
	VRHandsSystem() : CAutoGameSystemPerFrame( "EZ2VRHands" ), m_loadFailed( false ) {}

	void Clear()
	{
		if ( C_EZ2VRHands* hands = m_hands.Get() )
			hands->Release();
		m_hands = nullptr;
		m_modelIndex.Set( -1 );
		m_loadFailed = false;
	}

	void LevelShutdownPreEntity() override { Clear(); }
	void LevelShutdownPostEntity() override { Clear(); }

	void Update( float ) override {}

	C_EZ2VRHands* Get() { return m_hands.Get(); }

	void UpdateHands( const matrix3x4_t& headWorld, const matrix3x4_t handWorld[2],
		const bool handValid[2], const EZ2VR_InputState& input )
	{
		if ( !m_hands.Get() && !CreateHandsEntity() )
			return;
		if ( C_EZ2VRHands* hands = m_hands.Get() )
			hands->UpdateTracking( headWorld, handWorld, handValid, input );
	}

private:
	bool CreateHandsEntity()
	{
		if ( m_loadFailed )
			return false;
		if ( m_modelIndex.Get() == -1 )
		{
			if ( !filesystem->FileExists( kHandsModel, "GAME" ) )
			{
				Warning( "[EZ2VR] Missing '%s' on GAME; check the custom/* mount.\n", kHandsModel );
				m_loadFailed = true;
				return false;
			}
			m_modelIndex.Set( modelinfo->RegisterDynamicModel( kHandsModel, true ) );
		}

		const int index = m_modelIndex.Get();
		if ( IsDynamicModelIndex( index ) && modelinfo->IsDynamicModelLoading( index ) )
			return false;
		MDLCACHE_CRITICAL_SECTION();
		const model_t* model = index != -1 ? modelinfo->GetModel( index ) : nullptr;
		const char* loadedPath = model ? modelinfo->GetModelName( model ) : nullptr;
		if ( !loadedPath || Q_stricmp( loadedPath, kHandsModel ) || !modelinfo->GetStudiomodel( model ) )
		{
			Warning( "[EZ2VR] Could not load '%s' for the full-body hand rig.\n", kHandsModel );
			m_loadFailed = true;
			return false;
		}

		C_EZ2VRHands* hands = new C_EZ2VRHands;
		if ( !hands->InitializeAsClientEntityByIndex( index, RENDER_GROUP_OPAQUE_ENTITY ) )
		{
			hands->Release();
			Warning( "[EZ2VR] Could not initialize dynamic client entity '%s' (model index %d).\n", kHandsModel, index );
			m_loadFailed = true;
			return false;
		}
		hands->DontRecordInTools();
		hands->SetSolid( SOLID_NONE );
		const int idle = hands->LookupSequence( "idle" );
		hands->SetSequence( idle >= 0 ? idle : 0 );
		m_hands = hands;
		return true;
	}

	CHandle<C_EZ2VRHands> m_hands;
	CRefCountedModelIndex m_modelIndex;
	bool m_loadFailed;
};

VRHandsSystem g_vrHandsSystem;
}

C_EZ2VRHands::C_EZ2VRHands()
	: m_cachedStudioHdr( nullptr )
	, m_rigReady( false )
	, m_poseValid( false )
	, m_hasSolvedPose( false )
	, m_hasTorsoYaw( false )
	, m_modelUnitScale( 1.0f )
	, m_torsoYaw( 0.0f )
{
	for ( int hand = 0; hand < 2; ++hand )
	{
		m_armBones[hand].clavicle = -1;
		m_armBones[hand].upperArm = -1;
		m_armBones[hand].forearm = -1;
		m_armBones[hand].hand = -1;
		m_controllerValid[hand] = false;
		m_fingerOverrideActive[hand] = false;
		m_shoulder[hand].Init();
		m_solvedShoulder[hand].Init();
		m_elbow[hand].Init();
		m_wrist[hand].Init();
		m_gripError[hand] = 0.0f;
		for ( int finger = 0; finger < 5; ++finger )
			for ( int segment = 0; segment < 3; ++segment )
				m_armBones[hand].fingers[finger][segment] = -1;
	}
	m_torsoOrigin.Init();
	memset( &m_input, 0, sizeof( m_input ) );
}

bool C_EZ2VRHands::ShouldDraw()
{
	if ( !m_poseValid || !m_rigReady || !ez2vr_arms_enabled.GetBool() || !g_EZ2VRManager.IsEnabled()
		|| !g_EZ2VRManager.IsRenderingVREye() || !engine->IsInGame()
		|| engine->IsLevelMainMenuBackground() || engine->IsDrawingLoadingImage() )
		return false;
	return BaseClass::ShouldDraw();
}

void C_EZ2VRHands::GetRenderBounds( Vector& mins, Vector& maxs )
{
	mins.Init( -64.0f, -64.0f, -64.0f );
	maxs.Init( 64.0f, 64.0f, 64.0f );
}

void C_EZ2VRHands::UpdateTracking( const matrix3x4_t& headWorld, const matrix3x4_t handWorld[2],
	const bool handValid[2], const EZ2VR_InputState& input )
{
	memcpy( &m_headWorld, &headWorld, sizeof( m_headWorld ) );
	m_input = input;
	m_poseValid = true;
	for ( int hand = 0; hand < 2; ++hand )
	{
		memcpy( &m_controllerWorld[hand], &handWorld[hand], sizeof( m_controllerWorld[hand] ) );
		m_controllerValid[hand] = handValid[hand];
	}
	{
		MDLCACHE_CRITICAL_SECTION();
		CStudioHdr* studioHdr = GetModelPtr();
		if ( m_cachedStudioHdr != studioHdr )
			CacheRig( studioHdr );
	}
	if ( m_rigReady )
	{
		const float modelScale = m_modelUnitScale * ez2vr_arms_scale.GetFloat();
		if ( GetModelScale() != modelScale )
			SetModelScale( modelScale );
	}
	UpdateTorsoFrame();
	SetAbsOrigin( m_torsoOrigin );
	SetAbsAngles( QAngle( 0.0f, m_torsoYaw, 0.0f ) );
	InvalidateBoneCache();
}

void C_EZ2VRHands::UpdateTorsoFrame()
{
	QAngle headAngles;
	Vector headOrigin;
	MatrixAngles( m_headWorld, headAngles, headOrigin );
	if ( !m_hasTorsoYaw )
	{
		m_torsoYaw = headAngles.y;
		m_hasTorsoYaw = true;
	}
	else
	{
		const float delta = AngleDiff( headAngles.y, m_torsoYaw );
		const float comfortDeadzone = 28.0f;
		const float followDelta = fabsf( delta ) > comfortDeadzone
			? ( delta > 0.0f ? 1.0f : -1.0f ) * ( fabsf( delta ) - comfortDeadzone )
			: 0.0f;
		const float blend = ClampFloat( gpGlobals->frametime * 5.0f, 0.0f, 1.0f );
		m_torsoYaw = AngleNormalize( m_torsoYaw + followDelta * blend );
	}

	Vector forward, right, up;
	AngleVectors( QAngle( 0.0f, m_torsoYaw, 0.0f ), &forward, &right, &up );
	const Vector left = -right;
	const float down = ez2vr_shoulder_down.GetFloat();
	const float back = ez2vr_shoulder_back.GetFloat();
	const float width = ez2vr_shoulder_width.GetFloat();
	m_torsoOrigin = headOrigin - up * ( down * 0.5f ) - forward * ( back * 0.5f );
	for ( int hand = 0; hand < 2; ++hand )
	{
		const Vector outward = hand == 0 ? left : -left;
		m_shoulder[hand] = headOrigin - up * down - forward * back + outward * width;
	}
	SetAbsOrigin( m_torsoOrigin );
	SetAbsAngles( QAngle( 0.0f, m_torsoYaw, 0.0f ) );
}

int C_EZ2VRHands::FindBone( CStudioHdr* studioHdr, const char* name ) const
{
	for ( int i = 0; i < studioHdr->numbones(); ++i )
	{
		if ( !Q_stricmp( studioHdr->pBone( i )->pszName(), name ) )
			return i;
	}
	Warning( "[EZ2VR] '%s' is missing required bone '%s'.\n", kHandsModel, name );
	return -1;
}

bool C_EZ2VRHands::CacheRig( CStudioHdr* studioHdr )
{
	m_cachedStudioHdr = studioHdr;
	m_rigReady = false;
	m_hasSolvedPose = false;
	if ( !studioHdr || studioHdr->numbones() <= 0 || studioHdr->numbones() > MAXSTUDIOBONES )
	{
		Warning( "[EZ2VR] '%s' has no valid studio bone table.\n", kHandsModel );
		return false;
	}

	bool complete = FindBone( studioHdr, "ValveBiped.Bip01" ) >= 0;
	for ( int hand = 0; hand < 2; ++hand )
	{
		const char* side = hand == 0 ? "L" : "R";
		char name[96];
		Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_Clavicle", side );
		m_armBones[hand].clavicle = FindBone( studioHdr, name );
		Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_UpperArm", side );
		m_armBones[hand].upperArm = FindBone( studioHdr, name );
		Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_Forearm", side );
		m_armBones[hand].forearm = FindBone( studioHdr, name );
		Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_Hand", side );
		m_armBones[hand].hand = FindBone( studioHdr, name );
		complete = complete && m_armBones[hand].clavicle >= 0 && m_armBones[hand].upperArm >= 0
			&& m_armBones[hand].forearm >= 0 && m_armBones[hand].hand >= 0;
		for ( int finger = 0; finger < 5; ++finger )
		{
			for ( int segment = 0; segment < 3; ++segment )
			{
				if ( segment == 0 )
					Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_Finger%d", side, finger );
				else
					Q_snprintf( name, sizeof( name ), "ValveBiped.Bip01_%s_Finger%d%d", side, finger, segment );
				m_armBones[hand].fingers[finger][segment] = FindBone( studioHdr, name );
				complete = complete && m_armBones[hand].fingers[finger][segment] >= 0;
			}
		}
	}

	if ( !complete )
		return false;

	matrix3x4_t boneToModel[MAXSTUDIOBONES];
	for ( int bone = 0; bone < studioHdr->numbones(); ++bone )
		MatrixInvert( studioHdr->pBone( bone )->poseToBone, boneToModel[bone] );

	bool inchRig = true;
	bool meterRig = true;
	for ( int hand = 0; hand < 2; ++hand )
	{
		const ArmBones& arm = m_armBones[hand];
		const char* side = hand == 0 ? "L" : "R";
		if ( studioHdr->pBone( arm.upperArm )->parent != arm.clavicle
			|| studioHdr->pBone( arm.forearm )->parent != arm.upperArm
			|| studioHdr->pBone( arm.hand )->parent != arm.forearm )
		{
			Warning( "[EZ2VR] '%s' %s arm does not have the expected ValveBiped parent chain.\n", kHandsModel, side );
			return false;
		}

		const matrix3x4_t& modelToHand = studioHdr->pBone( arm.hand )->poseToBone;
		Vector thumb, middle, pinky;
		VectorTransform( MatrixOrigin( boneToModel[arm.fingers[0][0]] ), modelToHand, thumb );
		VectorTransform( MatrixOrigin( boneToModel[arm.fingers[2][0]] ), modelToHand, middle );
		VectorTransform( MatrixOrigin( boneToModel[arm.fingers[4][0]] ), modelToHand, pinky );
		Vector localFwd = middle;
		const float forwardLength = VectorNormalize( localFwd );
		Vector localThumbUp = RejectFromAxis( thumb - pinky, localFwd );
		const float thumbSpan = VectorNormalize( localThumbUp );
		if ( !( forwardLength > 0.0001f && thumbSpan > 0.0001f ) )
		{
			Warning( "[EZ2VR] '%s' %s hand landmarks cannot define an anatomical basis.\n", kHandsModel, side );
			return false;
		}
		const Vector localLeft = CrossProduct( localThumbUp, localFwd );
		// Columns are the anatomical axes in Hand bone space. The transpose maps bone coordinates into anatomy.
		m_handBoneToAnat[hand].Init( localFwd, localLeft, localThumbUp, Vector( 0.0f, 0.0f, 0.0f ) );
		MatrixInvert( m_handBoneToAnat[hand], m_anatToHandBone[hand] );
		const float palmSide = hand == 0 ? -1.0f : 1.0f;
		m_gripInAnatomy[hand].Init( forwardLength * 0.60f, palmSide * thumbSpan * 0.18f, 0.0f );

		const Vector shoulder = MatrixOrigin( boneToModel[arm.upperArm] );
		const Vector elbow = MatrixOrigin( boneToModel[arm.forearm] );
		const Vector wrist = MatrixOrigin( boneToModel[arm.hand] );
		const Vector upper = elbow - shoulder;
		const Vector forearm = wrist - elbow;
		m_upperArmLength[hand] = upper.Length();
		m_forearmLength[hand] = forearm.Length();
		m_handLength[hand] = ( MatrixOrigin( boneToModel[arm.fingers[2][2]] ) - wrist ).Length();
		if ( !( m_upperArmLength[hand] > 0.0001f && m_forearmLength[hand] > 0.0001f ) )
		{
			Warning( "[EZ2VR] '%s' %s arm has degenerate bind-pose segment lengths.\n", kHandsModel, side );
			return false;
		}
		inchRig = inchRig && HasHumanProportions( m_upperArmLength[hand], m_forearmLength[hand], m_handLength[hand], 1.0f );
		meterRig = meterRig && HasHumanProportions( m_upperArmLength[hand], m_forearmLength[hand], m_handLength[hand], kInchesPerMeter );

		Vector span = wrist - shoulder;
		VectorNormalize( span );
		Vector bindBend = RejectFromAxis( upper, span );
		// A nearly straight bind arm has no reliable elbow plane; use its own wrist anatomy.
		if ( bindBend.Length() < m_upperArmLength[hand] * 0.01f )
			VectorRotate( localThumbUp, boneToModel[arm.hand], bindBend );
		VectorNormalize( bindBend );
		if ( !CalibrateArmBone( studioHdr->pBone( arm.clavicle )->poseToBone,
				shoulder - MatrixOrigin( boneToModel[arm.clavicle] ), upper / m_upperArmLength[hand], m_clavicleBoneToFrame[hand] )
			|| !CalibrateArmBone( studioHdr->pBone( arm.upperArm )->poseToBone, upper, bindBend, m_upperArmBoneToFrame[hand] )
			|| !CalibrateArmBone( studioHdr->pBone( arm.forearm )->poseToBone, forearm, bindBend, m_forearmBoneToFrame[hand] ) )
		{
			Warning( "[EZ2VR] '%s' %s arm cannot define a bind-pose IK frame.\n", kHandsModel, side );
			return false;
		}
		ConcatTransforms( studioHdr->pBone( arm.forearm )->poseToBone, boneToModel[arm.hand], m_handToForearm[hand] );
		SetMatrixOrigin( m_handToForearm[hand], Vector( 0.0f, 0.0f, 0.0f ) );

		Vector palmDir;
		VectorRotate( localLeft * palmSide, boneToModel[arm.hand], palmDir );
		for ( int finger = 0; finger < 5; ++finger )
		{
			for ( int segment = 0; segment < 3; ++segment )
			{
				const int bone = arm.fingers[finger][segment];
				const int parent = segment == 0 ? arm.hand : arm.fingers[finger][segment - 1];
				if ( studioHdr->pBone( bone )->parent != parent )
				{
					Warning( "[EZ2VR] '%s' %s Finger%d has an unexpected parent chain.\n", kHandsModel, side, finger );
					return false;
				}
				const int link = segment == 2 ? 1 : segment;
				const int start = arm.fingers[finger][link];
				const int end = arm.fingers[finger][link + 1];
				const Vector fingerForward = MatrixOrigin( boneToModel[end] ) - MatrixOrigin( boneToModel[start] );
				// A positive angle about forward x palm turns the digit toward the palm.
				const Vector axis = CrossProduct( fingerForward, palmDir );
				Vector& localAxis = m_fingerCurlAxis[hand][finger][segment];
				VectorRotate( axis, studioHdr->pBone( parent )->poseToBone, localAxis );
				if ( !( VectorNormalize( localAxis ) > 0.0001f ) )
				{
					Warning( "[EZ2VR] '%s' %s Finger%d segment %d cannot define a curl axis.\n", kHandsModel, side, finger, segment );
					return false;
				}
			}
		}
	}

	if ( !inchRig && !meterRig )
	{
		Warning( "[EZ2VR] '%s' has unexpected proportions or inconsistent model units: L %.3f/%.3f/%.3f, R %.3f/%.3f/%.3f "
			"(raw L1/L2/handLength). Expected Source inches or legacy meters.\n", kHandsModel,
			m_upperArmLength[0], m_forearmLength[0], m_handLength[0], m_upperArmLength[1], m_forearmLength[1], m_handLength[1] );
		return false;
	}
	m_modelUnitScale = inchRig ? 1.0f : kInchesPerMeter;
	m_rigReady = true;
	return true;
}

void C_EZ2VRHands::WriteBonePose( int bone, const matrix3x4_t& rotation, const Vector& origin, CBoneBitList& boneComputed )
{
	matrix3x4_t& pose = GetBoneForWrite( bone );
	for ( int row = 0; row < 3; ++row )
		for ( int column = 0; column < 3; ++column )
			pose[row][column] = rotation[row][column] * GetModelScale();
	SetMatrixOrigin( pose, origin );
	boneComputed.MarkBone( bone );
}

void C_EZ2VRHands::SolveArm( int hand, const Vector& pole, const Vector& wrist,
	Vector& shoulder, Vector& bend, Vector& elbow )
{
	Vector forward, right, up;
	AngleVectors( QAngle( 0.0f, m_torsoYaw, 0.0f ), &forward, &right, &up );
	Vector direction = wrist - m_shoulder[hand];
	float distance = VectorNormalize( direction );
	if ( distance < 0.001f )
		direction = forward;
	const float upper = m_upperArmLength[hand] * GetModelScale();
	const float forearm = m_forearmLength[hand] * GetModelScale();
	const float minimumReach = fabsf( upper - forearm ) + 0.5f;
	const float maximumReach = upper + forearm - 0.1f;
	distance = ClampFloat( distance, minimumReach, maximumReach );
	// A tracked grip is authoritative; use shoulder motion rather than pulling the glove off the controller.
	shoulder = wrist - direction * distance;

	const float along = ( upper * upper + distance * distance - forearm * forearm ) / ( 2.0f * distance );
	const float height = sqrtf( fmaxf( 0.0f, upper * upper - along * along ) );
	bend = RejectFromAxis( pole, direction );
	if ( VectorNormalize( bend ) < 0.001f )
	{
		bend = RejectFromAxis( -up, direction );
		if ( VectorNormalize( bend ) < 0.001f )
		{
			bend = RejectFromAxis( right, direction );
			VectorNormalize( bend );
		}
	}
	elbow = shoulder + direction * along + bend * height;
}

void C_EZ2VRHands::RebuildHandChildren( int parent, int hand, CStudioHdr* studioHdr, Vector* pos,
	Quaternion q[], CBoneBitList& boneComputed, bool visited[MAXSTUDIOBONES] )
{
	for ( int bone = 0; bone < studioHdr->numbones(); ++bone )
	{
		const mstudiobone_t* boneInfo = studioHdr->pBone( bone );
		if ( boneInfo->parent != parent || visited[bone] )
			continue;
		visited[bone] = true;

		int finger = -1;
		int segment = -1;
		const bool isFinger = IsFingerBone( hand, bone, finger, segment );
		matrix3x4_t local;
		if ( isFinger && m_fingerOverrideActive[hand] )
		{
			memcpy( &local, &m_fingerOverride[hand][finger * 3 + segment], sizeof( local ) );
		}
		else
		{
			QuaternionMatrix( q[bone], pos[bone], local );
			if ( isFinger )
			{
				const bool grip = ( m_input.buttons & ( hand == 0 ? EZ2VR_KICK_RESERVE : EZ2VR_USE ) ) != 0;
				const uint32 faceButtons = hand == 0 ? EZ2VR_FLASHLIGHT | EZ2VR_MENU : EZ2VR_ALT_FIRE | EZ2VR_RELOAD;
				const float relaxed[] = { 14.0f, 18.0f, 29.0f, 36.0f, 43.0f };
				const float closed[] = { 48.0f, 90.0f, 87.0f, 94.0f, 100.0f };
				float close = grip ? 1.0f : 0.0f;
				if ( finger == 0 && !grip && ( m_input.buttons & faceButtons ) )
					close = 0.55f;
				else if ( finger == 1 )
					close = ClampFloat( hand == 0 ? m_input.leftTrigger : m_input.rightTrigger, 0.0f, 1.0f );
				const float segmentWeight[] = { 0.40f, 0.38f, 0.22f };
				const float angle = Lerp( close, relaxed[finger], closed[finger] ) * segmentWeight[segment];
				matrix3x4_t curlRotation;
				MatrixBuildRotationAboutAxis( m_fingerCurlAxis[hand][finger][segment], angle, curlRotation );
				ConcatTransforms( curlRotation, local, local );
				SetMatrixOrigin( local, pos[bone] );
			}
		}

		matrix3x4_t world;
		ConcatTransforms( GetBone( parent ), local, world );
		memcpy( &GetBoneForWrite( bone ), &world, sizeof( world ) );
		boneComputed.MarkBone( bone );
		RebuildHandChildren( bone, hand, studioHdr, pos, q, boneComputed, visited );
	}
}

bool C_EZ2VRHands::IsFingerBone( int hand, int bone, int& finger, int& segment ) const
{
	for ( int i = 0; i < 5; ++i )
	{
		for ( int j = 0; j < 3; ++j )
		{
			if ( m_armBones[hand].fingers[i][j] == bone )
			{
				finger = i;
				segment = j;
				return true;
			}
		}
	}
	return false;
}

void C_EZ2VRHands::BuildTransformations( CStudioHdr* studioHdr, Vector* pos, Quaternion q[],
	const matrix3x4_t& cameraTransform, int boneMask, CBoneBitList& boneComputed )
{
	BaseClass::BuildTransformations( studioHdr, pos, q, cameraTransform, boneMask, boneComputed );
	if ( !m_poseValid || !m_rigReady || studioHdr != m_cachedStudioHdr )
		return;

	const float width = ez2vr_shoulder_width.GetFloat();
	Vector forward, right, up;
	AngleVectors( QAngle( 0.0f, m_torsoYaw, 0.0f ), &forward, &right, &up );
	const Vector left = -right;
	for ( int hand = 0; hand < 2; ++hand )
	{
		const Vector outward = hand == 0 ? left : -left;
		Vector pole = -forward * 0.35f + outward * 0.65f - up * 0.70f;
		pole = pole * 0.75f + ( -up + outward * 0.10f ) * 0.25f;
		VectorNormalize( pole );

		matrix3x4_t targetPose;
		Vector wrist;
		if ( m_controllerValid[hand] )
		{
			const float mirror = hand == 0 ? 1.0f : -1.0f;
			matrix3x4_t localOffset;
			AngleMatrix( QAngle( ez2vr_hand_rot_p.GetFloat(), mirror * ez2vr_hand_rot_y.GetFloat(),
				mirror * ez2vr_hand_rot_r.GetFloat() ),
				Vector( ez2vr_hand_offset_x.GetFloat(), mirror * ez2vr_hand_offset_y.GetFloat(), ez2vr_hand_offset_z.GetFloat() ),
				localOffset );
			ConcatTransforms( m_controllerWorld[hand], localOffset, targetPose );
			Vector wristToGrip;
			VectorRotate( m_gripInAnatomy[hand] * GetModelScale(), targetPose, wristToGrip );
			wrist = MatrixOrigin( targetPose ) - wristToGrip;
		}
		else
		{
			wrist = m_shoulder[hand] + forward * 4.0f + outward * 4.0f - up * 14.0f;
			AngleMatrix( QAngle( 0.0f, m_torsoYaw, 0.0f ), targetPose );
		}

		Vector shoulder, bend, elbow;
		SolveArm( hand, pole, wrist, shoulder, bend, elbow );
		const ArmBones& arm = m_armBones[hand];
		const Vector clavicleOrigin = m_shoulder[hand] - outward * ( width * 0.45f );
		Vector clavicleDirection = shoulder - clavicleOrigin;
		if ( clavicleDirection.LengthSqr() < 0.0001f )
			clavicleDirection = outward;
		matrix3x4_t clavicleFrame, upperFrame, forearmFrame;
		if ( !BuildBasis( clavicleDirection, up, clavicleFrame )
			|| !BuildBasis( elbow - shoulder, bend, upperFrame )
			|| !BuildBasis( wrist - elbow, bend, forearmFrame ) )
		{
			Warning( "[EZ2VR] Cannot build solved %s arm frames.\n", hand == 0 ? "L" : "R" );
			m_hasSolvedPose = false;
			return;
		}
		matrix3x4_t clavicleRotation, upperRotation, forearmRotation, handPose;
		ConcatTransforms( clavicleFrame, m_clavicleBoneToFrame[hand], clavicleRotation );
		ConcatTransforms( upperFrame, m_upperArmBoneToFrame[hand], upperRotation );
		ConcatTransforms( forearmFrame, m_forearmBoneToFrame[hand], forearmRotation );
		ConcatTransforms( targetPose, m_anatToHandBone[hand], handPose );
		if ( m_controllerValid[hand] )
			ApplyWristTwist( m_handToForearm[hand], handPose, BasisAxis( forearmFrame, 0 ), forearmRotation );
		WriteBonePose( arm.clavicle, clavicleRotation, clavicleOrigin, boneComputed );
		WriteBonePose( arm.upperArm, upperRotation, shoulder, boneComputed );
		WriteBonePose( arm.forearm, forearmRotation, elbow, boneComputed );
		WriteBonePose( arm.hand, handPose, wrist, boneComputed );

		ConcatTransforms( handPose, m_handBoneToAnat[hand], m_anatomicalWorld[hand] );
		Vector gripInBone, grip;
		VectorRotate( m_gripInAnatomy[hand], m_handBoneToAnat[hand], gripInBone );
		VectorTransform( gripInBone, GetBone( arm.hand ), grip );
		SetMatrixOrigin( m_anatomicalWorld[hand], grip );
		m_gripError[hand] = m_controllerValid[hand] ? ( grip - MatrixOrigin( targetPose ) ).Length() : 0.0f;

		m_solvedShoulder[hand] = shoulder;
		m_elbow[hand] = elbow;
		m_wrist[hand] = wrist;
		bool visited[MAXSTUDIOBONES] = {};
		visited[arm.hand] = true;
		RebuildHandChildren( arm.hand, hand, studioHdr, pos, q, boneComputed, visited );
	}
	m_hasSolvedPose = true;
}

void C_EZ2VRHands::DrawDebug()
{
	if ( !ez2vr_arms_debug.GetBool() || !m_hasSolvedPose )
		return;

	const Color colors[] = { Color( 255, 0, 0, 255 ), Color( 0, 255, 0, 255 ), Color( 0, 96, 255, 255 ) };
	for ( int hand = 0; hand < 2; ++hand )
	{
		RenderLine( m_solvedShoulder[hand], m_elbow[hand], Color( 255, 220, 0, 255 ), true );
		RenderLine( m_elbow[hand], m_wrist[hand], Color( 0, 220, 255, 255 ), true );
		const Vector origin = MatrixOrigin( m_anatomicalWorld[hand] );
		for ( int axis = 0; axis < 3; ++axis )
		{
			const Vector direction = BasisAxis( m_anatomicalWorld[hand], axis );
			RenderLine( origin, origin + direction * 6.0f, colors[axis], true );
		}
	}
}

void C_EZ2VRHands::SetHandFingerOverride( int hand, const matrix3x4_t* localFingerPose, bool active )
{
	if ( hand < 0 || hand > 1 || ( active && !localFingerPose ) )
		return;
	m_fingerOverrideActive[hand] = active;
	if ( active )
		memcpy( m_fingerOverride[hand], localFingerPose, sizeof( m_fingerOverride[hand] ) );
	InvalidateBoneCache();
}

void C_EZ2VRHands::PrintDebugPose() const
{
	Msg( "[EZ2VR] vr_hands loaded=%d rig=%d solved=%d\n", m_cachedStudioHdr != nullptr, m_rigReady, m_hasSolvedPose );
	if ( !m_rigReady )
		return;

	Vector palmInward[2];
	const float scale = GetModelScale();
	for ( int hand = 0; hand < 2; ++hand )
	{
		const char* side = hand == 0 ? "L" : "R";
		Msg( "[EZ2VR] vr_hands %s L1=%.3f L2=%.3f handLength=%.3f in (raw=%.3f/%.3f/%.3f, model scale=%.3f)\n",
			side, m_upperArmLength[hand] * scale, m_forearmLength[hand] * scale, m_handLength[hand] * scale,
			m_upperArmLength[hand], m_forearmLength[hand], m_handLength[hand], scale );
		if ( !m_hasSolvedPose )
			continue;
		const Vector fingersFwd = BasisAxis( m_anatomicalWorld[hand], 0 );
		const Vector thumbUp = BasisAxis( m_anatomicalWorld[hand], 2 );
		palmInward[hand] = BasisAxis( m_anatomicalWorld[hand], 1 ) * ( hand == 0 ? -1.0f : 1.0f );
		const Vector grip = MatrixOrigin( m_anatomicalWorld[hand] );
		Msg( "[EZ2VR] vr_hands %s shoulder=(%.1f,%.1f,%.1f) elbow=(%.1f,%.1f,%.1f) wrist=(%.1f,%.1f,%.1f) "
			"grip=(%.1f,%.1f,%.1f) segments=(%.2f,%.2f) shoulderShift=%.2f in\n", side,
			m_solvedShoulder[hand].x, m_solvedShoulder[hand].y, m_solvedShoulder[hand].z,
			m_elbow[hand].x, m_elbow[hand].y, m_elbow[hand].z, m_wrist[hand].x, m_wrist[hand].y, m_wrist[hand].z,
			grip.x, grip.y, grip.z, ( m_elbow[hand] - m_solvedShoulder[hand] ).Length(),
			( m_wrist[hand] - m_elbow[hand] ).Length(), ( m_solvedShoulder[hand] - m_shoulder[hand] ).Length() );
		Msg( "[EZ2VR] vr_hands %s tracked=%d fingersFwd=(%.4f,%.4f,%.4f) thumbUp=(%.4f,%.4f,%.4f) "
			"palmInward=(%.4f,%.4f,%.4f)\n",
			side, m_controllerValid[hand], fingersFwd.x, fingersFwd.y, fingersFwd.z, thumbUp.x, thumbUp.y, thumbUp.z,
			palmInward[hand].x, palmInward[hand].y, palmInward[hand].z );
		if ( m_controllerValid[hand] )
			Msg( "[EZ2VR] vr_hands %s gripError=%.4f in (after ergonomic offset)\n", side, m_gripError[hand] );
	}
	if ( m_hasSolvedPose && m_controllerValid[0] && m_controllerValid[1] )
		Msg( "[EZ2VR] vr_hands dot(leftPalmInward, rightPalmInward)=%.4f (parallel forward grips: near -1)\n",
			DotProduct( palmInward[0], palmInward[1] ) );
}

void EZ2VR_UpdateHands( const matrix3x4_t& headWorld, const matrix3x4_t handWorld[2],
	const bool handValid[2], const EZ2VR_InputState& input )
{
	g_vrHandsSystem.UpdateHands( headWorld, handWorld, handValid, input );
}

void EZ2VR_ClearHands()
{
	g_vrHandsSystem.Clear();
}

C_EZ2VRHands* EZ2VR_GetHands()
{
	return g_vrHandsSystem.Get();
}

void EZ2VR_DrawHandsDebug()
{
	if ( C_EZ2VRHands* hands = g_vrHandsSystem.Get() )
		hands->DrawDebug();
}

bool EZ2VR_AreArmsEnabled()
{
	return ez2vr_arms_enabled.GetBool();
}

#endif
