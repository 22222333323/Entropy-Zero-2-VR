#ifndef EZ2VR_HANDS_H
#define EZ2VR_HANDS_H

#ifdef EZ2_VR
struct EZ2VR_InputState;
bool EZ2VR_GripDown( const EZ2VR_InputState &input, int hand );
bool EZ2VR_IsHandMeshHidden( int hand );
void EZ2VR_PublishHands( int commandNumber, const EZ2VR_InputState *input, int supportGripHand = -1 );
void EZ2VR_DrawHands();
void EZ2VR_DrawHoverHighlights();
void EZ2VR_TriggerKickVisual();
void EZ2VR_ReleaseHands();
#endif

#endif
