/* Living Panau far traffic, version 1. C and C++.
 *
 * LivingPanau.asi exports LivingPanauFarTrafficV1. Find it with
 * GetProcAddress(GetModuleHandleW(L"LivingPanau.asi"), "LivingPanauFarTrafficV1").
 *
 * Call it each frame the list is drawn. With no call for 3 s Living Panau pauses the far traffic simulation and
 * empties the list until the next call.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Light bits of LpFarVehicleV1.lights. */
#define LP_FAR_LIGHTS_ON 1u /* headlights and tail lights */

/* Kinds of LpFarVehicleV1.kind. */
#define LP_FAR_KIND_CAR 0u
#define LP_FAR_KIND_MOTORBIKE 1u

/* One far vehicle. 48 bytes. World space: x east, y up, z south, metres. */
typedef struct LpFarVehicleV1
{
    float position[3]; /* road surface at the lane centre */
    float forward[3];  /* unit vector of travel, following the road's slope */
    float speed;       /* m/s along forward */
    float fade;        /* 0-1 opacity: grows in after a spawn, falls to 0 at the hand-off circle and the outer range */
    uint32_t model;    /* model hash of a real vehicle seen near the player (CVehicle +0x414), 0 before any */
    uint32_t colour;   /* paint, 0x00RRGGBB */
    uint8_t kind;      /* LP_FAR_KIND_* */
    uint8_t lights;    /* LP_FAR_LIGHTS_* bits */
    uint8_t roadClass; /* 0 minor, 1 main, 2 highway */
    uint8_t reserved;
    uint32_t id;       /* same value while this vehicle lives */
} LpFarVehicleV1;

/* The far traffic list. The pointer LivingPanauFarTrafficV1 returns and the vehicles pointer stay valid for the
 * process lifetime.
 *
 * Living Panau rewrites the list once a frame on the game thread, before the world spawn pass. sequence is odd while
 * it writes. A reader on another thread reads sequence, copies count vehicles, and keeps the copy only when sequence
 * was even and has not changed. */
typedef struct LpFarTrafficV1
{
    uint32_t version;       /* 1 */
    uint32_t vehicleSize;   /* sizeof(LpFarVehicleV1) */
    volatile uint32_t sequence;
    uint32_t count;         /* vehicles in use, 0 when Far Traffic is Off */
    uint32_t capacity;      /* length of the vehicles array */
    float range;            /* m from the camera where far vehicles end, 0 when Off */
    float handoff[3];       /* centre of the game's road despawn circle; real traffic lives inside it */
    float handoffRadius;    /* m */
    const LpFarVehicleV1* vehicles;
} LpFarTrafficV1;

typedef const LpFarTrafficV1*(__cdecl* LivingPanauFarTrafficV1Function)(void);

#ifdef __cplusplus
}
#endif
