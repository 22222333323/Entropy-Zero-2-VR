// EZ2VR Bridge Header
// Provides interface for interacting with EZ2VR runtime with DXVK
#ifndef EZ2VR_BRIDGE_H
#define EZ2VR_BRIDGE_H

#include <stdint.h>

#if defined(_MSC_VER) || defined(__GNUC__)
#define EZ2VR_CALL __cdecl
#else
#define EZ2VR_CALL
#endif

#define EZ2VR_BRIDGE_VERSION 5u
#define EZ2VR_MENU_KEY_RB 16

#ifdef __cplusplus
extern "C" {
#endif

enum EZ2VR_Button {
  EZ2VR_FIRE         = 1u << 0,
  EZ2VR_ALT_FIRE     = 1u << 1,
  EZ2VR_USE          = 1u << 2,
  EZ2VR_RELOAD       = 1u << 3,
  EZ2VR_JUMP         = 1u << 4,
  EZ2VR_CROUCH       = 1u << 5,
  EZ2VR_SPRINT       = 1u << 6,
  EZ2VR_FLASHLIGHT   = 1u << 7,
  EZ2VR_MENU         = 1u << 8,
  EZ2VR_WEAPON_NEXT  = 1u << 9,
  EZ2VR_KICK_RESERVE = 1u << 10,
  EZ2VR_MENU_CLICK   = 1u << 11
};

typedef struct EZ2VR_InputState {
  float moveX, moveY;
  float turnX, turnY;
  float leftTrigger, rightTrigger;
  uint32_t buttons;
  int inputActive;
} EZ2VR_InputState;

enum EZ2VR_MenuMode {
  EZ2VR_MENU_HIDDEN,
  EZ2VR_MENU_NO_SCENE,
  EZ2VR_MENU_SCENE_OPAQUE,
  EZ2VR_MENU_SCENE_KEYED
};

uint32_t EZ2VR_CALL EZ2VR_GetBridgeVersion(void);
int EZ2VR_CALL EZ2VR_IsActive(void);
void EZ2VR_CALL EZ2VR_GetRecommendedRenderTargetSize(uint32_t* width, uint32_t* height);
int EZ2VR_CALL EZ2VR_GetProjectionRaw(int eye, float* left, float* right, float* top, float* bottom);
int EZ2VR_CALL EZ2VR_GetEyeToHeadTransform(int eye, float outMat3x4[12]);
int EZ2VR_CALL EZ2VR_GetHmdPose(float outMat3x4[12], int* outPoseValid);
int EZ2VR_CALL EZ2VR_GetControllerPose(int hand, float outMat3x4[12], int* outPoseValid);
int EZ2VR_CALL EZ2VR_GetInputState(EZ2VR_InputState* outState);
void EZ2VR_CALL EZ2VR_SetMenuOverlayMode(int mode, int recenterNow);
void EZ2VR_CALL EZ2VR_MarkMenuBackbuffer(int keyed);
int EZ2VR_CALL EZ2VR_GetMenuPointer(int* outHit, float* outU, float* outV, float* outHitDist);
void EZ2VR_CALL EZ2VR_SetAutoSubmitBackbuffer(int enabled);
int EZ2VR_CALL EZ2VR_WaitGetPoses(void);
int EZ2VR_CALL EZ2VR_SubmitActiveRT(int eye);
int EZ2VR_CALL EZ2VR_CaptureActiveRT(int eye, uint32_t srcWidth, uint32_t srcHeight);
void EZ2VR_CALL EZ2VR_GetLastError(char* buf, uint32_t bufSize);
void EZ2VR_CALL EZ2VR_TriggerHaptic(int hand, float durationSec, float frequency, float amplitude);

typedef uint32_t (EZ2VR_CALL *EZ2VR_GetBridgeVersionFn)(void);
typedef int (EZ2VR_CALL *EZ2VR_IsActiveFn)(void);
typedef void (EZ2VR_CALL *EZ2VR_GetRecommendedRenderTargetSizeFn)(uint32_t* width, uint32_t* height);
typedef int (EZ2VR_CALL *EZ2VR_GetProjectionRawFn)(int eye, float* left, float* right, float* top, float* bottom);
typedef int (EZ2VR_CALL *EZ2VR_GetEyeToHeadTransformFn)(int eye, float outMat3x4[12]);
typedef int (EZ2VR_CALL *EZ2VR_GetHmdPoseFn)(float outMat3x4[12], int* outPoseValid);
typedef int (EZ2VR_CALL *EZ2VR_GetControllerPoseFn)(int hand, float outMat3x4[12], int* outPoseValid);
typedef int (EZ2VR_CALL *EZ2VR_GetInputStateFn)(EZ2VR_InputState* outState);
typedef void (EZ2VR_CALL *EZ2VR_SetMenuOverlayModeFn)(int mode, int recenterNow);
typedef void (EZ2VR_CALL *EZ2VR_MarkMenuBackbufferFn)(int keyed);
typedef int (EZ2VR_CALL *EZ2VR_GetMenuPointerFn)(int* outHit, float* outU, float* outV, float* outHitDist);
typedef void (EZ2VR_CALL *EZ2VR_SetAutoSubmitBackbufferFn)(int enabled);
typedef int (EZ2VR_CALL *EZ2VR_WaitGetPosesFn)(void);
typedef int (EZ2VR_CALL *EZ2VR_SubmitActiveRTFn)(int eye);
typedef int (EZ2VR_CALL *EZ2VR_CaptureActiveRTFn)(int eye, uint32_t srcWidth, uint32_t srcHeight);
typedef void (EZ2VR_CALL *EZ2VR_GetLastErrorFn)(char* buf, uint32_t bufSize);
typedef void (EZ2VR_CALL *EZ2VR_TriggerHapticFn)(int hand, float durationSec, float frequency, float amplitude);

#ifdef __cplusplus
}
#endif

#endif
