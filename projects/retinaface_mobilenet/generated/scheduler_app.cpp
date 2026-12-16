// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "retinaface_image_config.hpp"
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
#define CAPTURE_INTERNAL_ID 0
#define CLOCK_INTERNAL_ID 1
#define DISPLAY_INTERNAL_ID 2
#define INFERENCE_INTERNAL_ID 3
#define PLAYBACK_STOP_INTERNAL_ID 4
#define POSTPROCESS_INTERNAL_ID 5
#define PREPROCESS_INTERNAL_ID 6

/* Initialize the selectors global IDs in each class */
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
    SdsPictureSource *capture;
    ImageFrameClock *clock;
    Display *display;
    Inference *inference;
    SdsPicturePlaybackStop *playback_stop;
    Postprocess *postprocess;
    Preprocess *preprocess;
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

    nodes.capture = new (std::nothrow) SdsPictureSource(evtQueue,params->capture);
    if (nodes.capture==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_CAPTURE_ID]=createStreamNode(*nodes.capture);
    nodes.capture->setID(STREAM_APP_CAPTURE_ID);

    nodes.clock = new (std::nothrow) ImageFrameClock(evtQueue);
    if (nodes.clock==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_CLOCK_ID]=createStreamNode(*nodes.clock);
    nodes.clock->setID(STREAM_APP_CLOCK_ID);

    nodes.display = new (std::nothrow) Display(evtQueue,params->display);
    if (nodes.display==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DISPLAY_ID]=createStreamNode(*nodes.display);
    nodes.display->setID(STREAM_APP_DISPLAY_ID);

    nodes.inference = new (std::nothrow) Inference(evtQueue,params->inference);
    if (nodes.inference==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.playback_stop = new (std::nothrow) SdsPicturePlaybackStop(params->playback_stop);
    if (nodes.playback_stop==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PLAYBACK_STOP_ID]=createStreamNode(*nodes.playback_stop);
    nodes.playback_stop->setID(STREAM_APP_PLAYBACK_STOP_ID);

    nodes.postprocess = new (std::nothrow) Postprocess(evtQueue,params->postprocess);
    if (nodes.postprocess==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.preprocess = new (std::nothrow) Preprocess(evtQueue,params->preprocess);
    if (nodes.preprocess==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }


/* Subscribe nodes for the event system*/
    nodes.clock->subscribe(0,*nodes.capture,0);
    nodes.capture->subscribe(0,*nodes.preprocess,0);
    nodes.capture->subscribe(1,*nodes.playback_stop,0);
    nodes.preprocess->subscribe(0,*nodes.display,0);
    nodes.preprocess->subscribe(0,*nodes.inference,0);
    nodes.inference->subscribe(0,*nodes.postprocess,0);
    nodes.postprocess->subscribe(0,*nodes.display,1);
    nodes.display->subscribe(0,*nodes.clock,0);

    initError = CG_SUCCESS;
    initError = nodes.capture->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.clock->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.display->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.inference->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.playback_stop->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.postprocess->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.preprocess->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{

    if (nodes.capture!=NULL)
    {
        delete nodes.capture;
        nodes.capture = nullptr;
    }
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
    if (nodes.playback_stop!=NULL)
    {
        delete nodes.playback_stop;
        nodes.playback_stop = nullptr;
    }
    if (nodes.postprocess!=NULL)
    {
        delete nodes.postprocess;
        nodes.postprocess = nullptr;
    }
    if (nodes.preprocess!=NULL)
    {
        delete nodes.preprocess;
        nodes.preprocess = nullptr;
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
