#ifndef EZ2VR_HUD_H
#define EZ2VR_HUD_H

#ifdef EZ2_VR
class CUserCmd;
class CViewSetup;

enum EZ2VR_SquadGesture_t
{
	EZ2VR_GESTURE_NONE = 0,
	EZ2VR_GESTURE_POINT,
	EZ2VR_GESTURE_SEND_THRUST,
	EZ2VR_GESTURE_RECALL_WAVE
};

bool EZ2VR_UpdateWeaponWheel( CUserCmd &cmd, bool down, bool pressed );
void EZ2VR_CancelWeaponWheel();
bool EZ2VR_UpdateSquadCommand( bool buttonDown, bool buttonPressed, bool recallTriggerPressed );
void EZ2VR_CancelSquadCommand();
bool EZ2VR_GetSquadGesture( int &hand, EZ2VR_SquadGesture_t &gesture, float &elapsed );
void EZ2VR_DrawNVGWorldEffects( const CViewSetup &view );
void EZ2VR_DrawNVGOverlay( const CViewSetup &view );
void EZ2VR_DrawHud();
void EZ2VR_ReleaseHud();
void EZ2VR_SetHudArmor( int armor );
bool EZ2VR_HidesHudElement( const char *name );
#endif

#endif
