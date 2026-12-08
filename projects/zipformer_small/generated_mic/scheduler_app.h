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
#define STREAM_APP_NB_IDENTIFIED_NODES 7
#define STREAM_APP_LOG_MEL_ID 0
#define STREAM_APP_MICROPHONE_ID 1
#define STREAM_APP_ENCODER_ID 2
#define STREAM_APP_GREEDY_DECODE_ID 3
#define STREAM_APP_JOINER_ID 4
#define STREAM_APP_LCD_ID 5
#define STREAM_APP_PREDICTOR_ID 6

#define STREAM_APP_SCHED_LEN 2

/* Selectors global identifiers */
#define SEL_ASR_WINDOW_ID 100
#define SEL_ASR_ENCODED_ID 101
#define SEL_ASR_TOKENS_ID 102
#define SEL_ASR_COMPLETE_ID 103
#define SEL_ASR_PREDICT_ID 104
#define SEL_ASR_JOIN_ID 105
#define SEL_ASR_DRAIN_ID 106

extern CStreamNode* get_scheduler_app_node(int32_t nodeID);

extern int init_scheduler_app(void *evtQueue_,AppParams *params);
extern void free_scheduler_app();
extern uint32_t scheduler_app(int *error);
extern void reset_fifos_scheduler_app(int all);

#ifdef   __cplusplus
}
#endif

#endif

