#pragma once

#ifdef EZ2_VR

#include "c_baseanimating.h"
#include "ez2vr_bridge.h"

class C_EZ2VRHands : public C_BaseAnimating
{
public:
	DECLARE_CLASS( C_EZ2VRHands, C_BaseAnimating );

	C_EZ2VRHands();

	bool ShouldDraw() override;
	void GetRenderBounds( Vector& mins, Vector& maxs ) override;
	void BuildTransformations( CStudioHdr* studioHdr, Vector* pos, Quaternion q[],
		const matrix3x4_t& cameraTransform, int boneMask, CBoneBitList& boneComputed ) override;
	void UpdateTracking( const matrix3x4_t& headWorld, const matrix3x4_t handWorld[2],
		const bool handValid[2], const EZ2VR_InputState& input );
	// Local transforms are ordered Finger0..4, proximal/intermediate/distal per finger.
	void SetHandFingerOverride( int hand, const matrix3x4_t* localFingerPose, bool active );
	void DrawDebug();
	void PrintDebugPose() const;

private:
	struct ArmBones
	{
		int clavicle;
		int upperArm;
		int forearm;
		int hand;
		int fingers[5][3];
	};

	bool CacheRig( CStudioHdr* studioHdr );
	int FindBone( CStudioHdr* studioHdr, const char* name ) const;
	void SolveArm( int hand, const Vector& pole, const Vector& wrist, Vector& shoulder, Vector& bend, Vector& elbow );
	void WriteBonePose( int bone, const matrix3x4_t& rotation, const Vector& origin, CBoneBitList& boneComputed );
	void RebuildHandChildren( int parent, int hand, CStudioHdr* studioHdr, Vector* pos, Quaternion q[],
		CBoneBitList& boneComputed, bool visited[MAXSTUDIOBONES] );
	bool IsFingerBone( int hand, int bone, int& finger, int& segment ) const;
	void UpdateTorsoFrame();

	ArmBones m_armBones[2];
	matrix3x4_t m_handBoneToAnat[2];
	matrix3x4_t m_anatToHandBone[2];
	Vector m_gripInAnatomy[2];
	matrix3x4_t m_clavicleBoneToFrame[2];
	matrix3x4_t m_upperArmBoneToFrame[2];
	matrix3x4_t m_forearmBoneToFrame[2];
	matrix3x4_t m_handToForearm[2];
	Vector m_fingerCurlAxis[2][5][3];
	CStudioHdr* m_cachedStudioHdr;
	bool m_rigReady;
	bool m_poseValid;
	bool m_hasSolvedPose;
	bool m_hasTorsoYaw;
	float m_upperArmLength[2];
	float m_forearmLength[2];
	float m_handLength[2];
	float m_modelUnitScale;
	float m_torsoYaw;
	Vector m_torsoOrigin;
	Vector m_shoulder[2];
	Vector m_solvedShoulder[2];
	Vector m_elbow[2];
	Vector m_wrist[2];
	float m_gripError[2];
	matrix3x4_t m_anatomicalWorld[2];
	matrix3x4_t m_headWorld;
	matrix3x4_t m_controllerWorld[2];
	bool m_controllerValid[2];
	EZ2VR_InputState m_input;
	matrix3x4_t m_fingerOverride[2][15];
	bool m_fingerOverrideActive[2];
};

void EZ2VR_UpdateHands( const matrix3x4_t& headWorld, const matrix3x4_t handWorld[2],
	const bool handValid[2], const EZ2VR_InputState& input );
void EZ2VR_ClearHands();
C_EZ2VRHands* EZ2VR_GetHands();
void EZ2VR_DrawHandsDebug();
bool EZ2VR_AreArmsEnabled();

#endif
