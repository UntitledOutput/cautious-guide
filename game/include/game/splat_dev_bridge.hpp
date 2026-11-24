#pragma once

#include <stdint.h>

#define SPDB_MAPPING_NAME_A "Local\\SplatDevBridge"
#define SPDB_MAPPING_NAME_W L"Local\\SplatDevBridge"
#define SPDB_MAGIC_0 'S'
#define SPDB_MAGIC_1 'P'
#define SPDB_MAGIC_2 'D'
#define SPDB_MAGIC_3 'B'
#define SPDB_VERSION 1
#define SPDB_MAX_SLOTS 16
#define SPDB_SLOT_NAME_LEN 32

#define SPDB_CAM_UP_DERIVED 0x1u
#define SPDB_CAM_FOV_FROM_RADIANS 0x2u
#define SPDB_CAM_YAW_VALID 0x4u

#define SPDB_PAUSE_NONE 0u
#define SPDB_PAUSE_PAUSE 1u
#define SPDB_PAUSE_RESUME 2u

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 4)

typedef struct SpdbVec3
{
	float x;
	float y;
	float z;
} SpdbVec3;

typedef struct SpdbCamera
{
	uint32_t valid;
	uint32_t guest_address;
	SpdbVec3 position;
	SpdbVec3 look_at;
	SpdbVec3 up;
	float fov_deg;
	float fov_raw;
	float near_z;
	float far_z;
	float aim;
	float yaw_deg;
	uint32_t flags;
} SpdbCamera;

typedef struct SpdbPlayer
{
	uint32_t valid;
	uint32_t guest_address;
	SpdbVec3 position;
	SpdbVec3 camera_target;
	int32_t grounded;
	uint32_t reserved;
} SpdbPlayer;

typedef struct SpdbSlot
{
	char name[SPDB_SLOT_NAME_LEN];
	float value[4];
	uint32_t used;
	uint32_t frame_low;
} SpdbSlot;

typedef struct SpdbControl
{
	volatile uint32_t cmd_seq;
	uint32_t pause;
	uint32_t step_frames;
	uint32_t capture_frames;
	uint32_t reserved[4];
} SpdbControl;

typedef struct SpdbControlAck
{
	volatile uint32_t cmd_ack;
	int32_t last_result;
	uint32_t reserved[2];
} SpdbControlAck;

typedef struct SplatDevBridge
{
	char magic[4];
	uint32_t version;
	uint32_t struct_size;
	volatile uint32_t seq;
	uint64_t frame;
	uint32_t paused;
	uint32_t game_running;
	uint32_t version_check_passed;
	uint32_t slot_count;
	SpdbCamera camera;
	SpdbPlayer player;
	SpdbSlot slots[SPDB_MAX_SLOTS];
	SpdbControl control;
	SpdbControlAck ack;
} SplatDevBridge;

#pragma pack(pop)

#ifdef __cplusplus
}
#endif
