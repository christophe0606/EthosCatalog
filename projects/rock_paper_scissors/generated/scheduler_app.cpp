// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "rps_config.hpp"
#include "stream_platform_config.hpp"
#include "cg_enums.h"
#include "StreamNode.hpp"
#include "cstream_node.h"
#include "IdentifiedNode.hpp"
#include "EventQueue.hpp"
#include "GenericNodes.hpp"
#include "AppNodes.hpp"
#include "scheduler_app.h"

#if !defined(CHECKERROR)
#define CHECKERROR       if (cgStaticError < 0) \
       {\
         goto errorHandling;\
       }

#endif


#if !defined(CG_BEFORE_ITERATION)
#define CG_BEFORE_ITERATION
#endif

#if !defined(CG_AFTER_ITERATION)
#define CG_AFTER_ITERATION
#endif

#if !defined(CG_BEFORE_SCHEDULE)
#define CG_BEFORE_SCHEDULE
#endif

#if !defined(CG_AFTER_SCHEDULE)
#define CG_AFTER_SCHEDULE
#endif

#if !defined(CG_BEFORE_BUFFER)
#define CG_BEFORE_BUFFER
#endif

#if !defined(CG_BEFORE_FIFO_BUFFERS)
#define CG_BEFORE_FIFO_BUFFERS
#endif

#if !defined(CG_BEFORE_FIFO_INIT)
#define CG_BEFORE_FIFO_INIT
#endif

#if !defined(CG_BEFORE_NODE_INIT)
#define CG_BEFORE_NODE_INIT
#endif

#if !defined(CG_AFTER_INCLUDES)
#define CG_AFTER_INCLUDES
#endif

#if !defined(CG_BEFORE_SCHEDULER_FUNCTION)
#define CG_BEFORE_SCHEDULER_FUNCTION
#endif

#if !defined(CG_BEFORE_NODE_EXECUTION)
#define CG_BEFORE_NODE_EXECUTION(ID)
#endif

#if !defined(CG_AFTER_NODE_EXECUTION)
#define CG_AFTER_NODE_EXECUTION(ID)
#endif





CG_AFTER_INCLUDES


using namespace arm_cmsis_stream;

/*

Description of the scheduling.

*/

/*

Internal ID identification for the nodes

*/
#define CLOCK_INTERNAL_ID 0
#define DISPLAY_INTERNAL_ID 1
#define INFERENCE_INTERNAL_ID 2
#define ML_OUT_INTERNAL_ID 3
#define ML_RAW_OUTPUT_INTERNAL_ID 4
#define ML_RESULT_INTERNAL_ID 5
#define PLAYBACK_STOP_INTERNAL_ID 6
#define REPLAY_INTERNAL_ID 7

/* Initialize the selectors global IDs in each class */
std::array<uint16_t,1> RpsDisplay::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,1> RpsInference::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,1> SdsPictureSink::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,4> SdsPictureSource::selectors = {SEL_PICTURE_ID, SEL_PICTUREEND_ID, SEL_PICTUREERROR_ID, SEL_PICTUREDROPPED_ID};


/***********

Node identification

************/
static CStreamNode identifiedNodes[STREAM_APP_NB_IDENTIFIED_NODES]={0};

CG_BEFORE_FIFO_BUFFERS
/***********

FIFO buffers

************/



typedef struct {
    ImageFrameClock *clock;
    RpsDisplay *display;
    RpsInference *inference;
    SdsPictureSink *ml_out;
    SdsPictureSink *ml_raw_output;
    SdsPictureSink *ml_result;
    SdsPicturePlaybackStop *playback_stop;
    SdsPictureSource *replay;
} nodes_t;



static nodes_t nodes={0};

CStreamNode* get_scheduler_app_node(int32_t nodeID)
{
    if (nodeID >= STREAM_APP_NB_IDENTIFIED_NODES)
    {
        return(nullptr);
    }
    if (nodeID < 0)
    {
        return(nullptr);
    }
    return(&identifiedNodes[nodeID]);
}

int init_scheduler_app(void *evtQueue_,AppParams *params)
{
    EventQueue *evtQueue = reinterpret_cast<EventQueue *>(evtQueue_);
    (void)evtQueue;

    CG_BEFORE_FIFO_INIT;

    CG_BEFORE_NODE_INIT;
    cg_status initError;

    nodes.clock = new (std::nothrow) ImageFrameClock(evtQueue);
    if (nodes.clock==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_CLOCK_ID]=createStreamNode(*nodes.clock);
    nodes.clock->setID(STREAM_APP_CLOCK_ID);

    nodes.display = new (std::nothrow) RpsDisplay(evtQueue);
    if (nodes.display==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DISPLAY_ID]=createStreamNode(*nodes.display);
    nodes.display->setID(STREAM_APP_DISPLAY_ID);

    nodes.inference = new (std::nothrow) RpsInference(evtQueue,params->hardware.model,rpsOutputPool);
    if (nodes.inference==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_INFERENCE_ID]=createStreamNode(*nodes.inference);
    nodes.inference->setID(STREAM_APP_INFERENCE_ID);

    nodes.ml_out = new (std::nothrow) SdsPictureSink(rpsRecorderParams[0]);
    if (nodes.ml_out==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.ml_raw_output = new (std::nothrow) SdsPictureSink(rpsRecorderParams[2]);
    if (nodes.ml_raw_output==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.ml_result = new (std::nothrow) SdsPictureSink(rpsRecorderParams[1]);
    if (nodes.ml_result==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.playback_stop = new (std::nothrow) SdsPicturePlaybackStop(params->hardware.sds);
    if (nodes.playback_stop==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PLAYBACK_STOP_ID]=createStreamNode(*nodes.playback_stop);
    nodes.playback_stop->setID(STREAM_APP_PLAYBACK_STOP_ID);

    nodes.replay = new (std::nothrow) SdsPictureSource(evtQueue,rpsReplayParams);
    if (nodes.replay==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_REPLAY_ID]=createStreamNode(*nodes.replay);
    nodes.replay->setID(STREAM_APP_REPLAY_ID);


/* Subscribe nodes for the event system*/
    nodes.clock->subscribe(0,*nodes.replay,0);
    nodes.replay->subscribe(1,*nodes.playback_stop,0);
    nodes.replay->subscribe(0,*nodes.inference,0);
    nodes.replay->subscribe(0,*nodes.display,0);
    nodes.inference->subscribe(0,*nodes.ml_out,0);
    nodes.inference->subscribe(1,*nodes.ml_result,0);
    nodes.inference->subscribe(2,*nodes.ml_raw_output,0);
    nodes.inference->subscribe(1,*nodes.display,1);
    nodes.display->subscribe(0,*nodes.clock,0);

    initError = CG_SUCCESS;
    initError = nodes.clock->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.display->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.inference->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.ml_out->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.ml_raw_output->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.ml_result->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.playback_stop->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.replay->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{

    if (nodes.clock!=NULL)
    {
        delete nodes.clock;
        nodes.clock = nullptr;
    }
    if (nodes.display!=NULL)
    {
        delete nodes.display;
        nodes.display = nullptr;
    }
    if (nodes.inference!=NULL)
    {
        delete nodes.inference;
        nodes.inference = nullptr;
    }
    if (nodes.ml_out!=NULL)
    {
        delete nodes.ml_out;
        nodes.ml_out = nullptr;
    }
    if (nodes.ml_raw_output!=NULL)
    {
        delete nodes.ml_raw_output;
        nodes.ml_raw_output = nullptr;
    }
    if (nodes.ml_result!=NULL)
    {
        delete nodes.ml_result;
        nodes.ml_result = nullptr;
    }
    if (nodes.playback_stop!=NULL)
    {
        delete nodes.playback_stop;
        nodes.playback_stop = nullptr;
    }
    if (nodes.replay!=NULL)
    {
        delete nodes.replay;
        nodes.replay = nullptr;
    }
}

void reset_fifos_scheduler_app(int all)
{
   // Buffers are set to zero too
   if (all)
   {
   }
}


CG_BEFORE_SCHEDULER_FUNCTION
uint32_t scheduler_app(int *error)
{
        *error=CG_STOP_SCHEDULER;
#if !defined(CG_EVENTS_MULTI_THREAD)
    while(1){
        // To have possibility to process the event queue
        CG_BEFORE_ITERATION;
    };
#endif
    return(0);
}
