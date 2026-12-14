// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "detection_image_config.hpp"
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
#define CAMERA_INTERNAL_ID 0
#define CLOCK_INTERNAL_ID 1
#define CROP_INTERNAL_ID 2
#define DECODE_INTERNAL_ID 3
#define DISPLAY_INTERNAL_ID 4
#define GRAY_INTERNAL_ID 5
#define NETWORK_INTERNAL_ID 6
#define NMS_INTERNAL_ID 7



/***********

Node identification

************/
static CStreamNode identifiedNodes[STREAM_APP_NB_IDENTIFIED_NODES]={0};

CG_BEFORE_FIFO_BUFFERS
/***********

FIFO buffers

************/



typedef struct {
    CameraCapture *camera;
    ImageFrameClock *clock;
    Rgb565CenterCrop *crop;
    FaceDecode *decode;
    FaceDisplay *display;
    Rgb888ToGrayInt8 *gray;
    FaceInference *network;
    NonMaximumSuppression *nms;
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

    nodes.camera = new (std::nothrow) CameraCapture(evtQueue,params->camera);
    if (nodes.camera==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.clock = new (std::nothrow) ImageFrameClock(evtQueue);
    if (nodes.clock==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_CLOCK_ID]=createStreamNode(*nodes.clock);
    nodes.clock->setID(STREAM_APP_CLOCK_ID);

    nodes.crop = new (std::nothrow) Rgb565CenterCrop(evtQueue,params->crop,params->crop.pool,params->crop.resize != 0);
    if (nodes.crop==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.decode = new (std::nothrow) FaceDecode(evtQueue,params->decode,params->decode.pool);
    if (nodes.decode==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.display = new (std::nothrow) FaceDisplay(evtQueue,params->display);
    if (nodes.display==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.gray = new (std::nothrow) Rgb888ToGrayInt8(evtQueue,params->gray.pool);
    if (nodes.gray==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.network = new (std::nothrow) FaceInference(evtQueue,params->network,params->network.pool);
    if (nodes.network==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.nms = new (std::nothrow) NonMaximumSuppression(evtQueue,params->nms,params->nms.pool);
    if (nodes.nms==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }


/* Subscribe nodes for the event system*/
    nodes.clock->subscribe(0,*nodes.camera,0);
    nodes.camera->subscribe(0,*nodes.crop,0);
    nodes.crop->subscribe(0,*nodes.gray,0);
    nodes.crop->subscribe(0,*nodes.display,0);
    nodes.gray->subscribe(0,*nodes.network,0);
    nodes.network->subscribe(0,*nodes.decode,0);
    nodes.decode->subscribe(0,*nodes.nms,0);
    nodes.nms->subscribe(0,*nodes.display,1);
    nodes.display->subscribe(0,*nodes.clock,0);

    initError = CG_SUCCESS;
    initError = nodes.camera->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.clock->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.crop->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.decode->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.display->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.gray->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.network->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.nms->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{

    if (nodes.camera!=NULL)
    {
        delete nodes.camera;
        nodes.camera = nullptr;
    }
    if (nodes.clock!=NULL)
    {
        delete nodes.clock;
        nodes.clock = nullptr;
    }
    if (nodes.crop!=NULL)
    {
        delete nodes.crop;
        nodes.crop = nullptr;
    }
    if (nodes.decode!=NULL)
    {
        delete nodes.decode;
        nodes.decode = nullptr;
    }
    if (nodes.display!=NULL)
    {
        delete nodes.display;
        nodes.display = nullptr;
    }
    if (nodes.gray!=NULL)
    {
        delete nodes.gray;
        nodes.gray = nullptr;
    }
    if (nodes.network!=NULL)
    {
        delete nodes.network;
        nodes.network = nullptr;
    }
    if (nodes.nms!=NULL)
    {
        delete nodes.nms;
        nodes.nms = nullptr;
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
