// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/

#ifndef SCHEDULER_APP_H_
#define SCHEDULER_APP_H_


#include <stdint.h>

#ifdef   __cplusplus
extern "C"
{
#endif

#include "cstream_node.h"


/* Node identifiers */
#define STREAM_APP_NB_IDENTIFIED_NODES 6
#define STREAM_APP_LCD_ID 0
#define STREAM_APP_RECORD_ID 1
#define STREAM_APP_REPLAY_ID 2
#define STREAM_APP_STITCH_ID 3
#define STREAM_APP_TILES_ID 4
#define STREAM_APP_UPSCALE_ID 5

#define STREAM_APP_SCHED_LEN 0

/* Selectors global identifiers */
#define SEL_PICTURE_ID 100
#define SEL_PICTUREEND_ID 101
#define SEL_PICTUREERROR_ID 102
#define SEL_PICTUREDROPPED_ID 103
#define SEL_TILERESULT_ID 104
#define SEL_NEXTTILE_ID 105
#define SEL_TILE_ID 106

extern CStreamNode* get_scheduler_app_node(int32_t nodeID);

extern int init_scheduler_app(void *evtQueue_,AppParams *params);
extern void free_scheduler_app();
extern uint32_t scheduler_app(int *error);
extern void reset_fifos_scheduler_app(int all);

#ifdef   __cplusplus
}
#endif

#endif

