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
#define CAMERA_INTERNAL_ID 0
#define CAMERA_RECORD_INTERNAL_ID 1
#define CENTER_CROP_RESIZE_INTERNAL_ID 2
#define CLOCK_INTERNAL_ID 3
#define DISPLAY_INTERNAL_ID 4
#define INFERENCE_INTERNAL_ID 5
#define ML_OUT_INTERNAL_ID 6
#define ML_RAW_OUTPUT_INTERNAL_ID 7
#define ML_RESULT_INTERNAL_ID 8
#define ROTATE_CLOCKWISE_INTERNAL_ID 9

/* Initialize the selectors global IDs in each class */
std::array<uint16_t,1> SdsPictureSink::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,1> RpsDisplay::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,1> RpsInference::selectors = {SEL_PICTURE_ID};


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
    SdsPictureSink *camera_record;
    Rgb565CenterCrop *center_crop_resize;
    ImageFrameClock *clock;
    RpsDisplay *display;
    RpsInference *inference;
    SdsPictureSink *ml_out;
    SdsPictureSink *ml_raw_output;
    SdsPictureSink *ml_result;
    Rgb565RotateClockwise *rotate_clockwise;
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

    nodes.camera_record = new (std::nothrow) SdsPictureSink(cameraRecorderParams);
    if (nodes.camera_record==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.center_crop_resize = new (std::nothrow) Rgb565CenterCrop(evtQueue,params->center_crop_resize,rpsInputPool,true);
    if (nodes.center_crop_resize==NULL)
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

    nodes.rotate_clockwise = new (std::nothrow) Rgb565RotateClockwise(evtQueue,rpsRotatedCameraPool);
    if (nodes.rotate_clockwise==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_ROTATE_CLOCKWISE_ID]=createStreamNode(*nodes.rotate_clockwise);
    nodes.rotate_clockwise->setID(STREAM_APP_ROTATE_CLOCKWISE_ID);


/* Subscribe nodes for the event system*/
    nodes.clock->subscribe(0,*nodes.camera,0);
    nodes.camera->subscribe(0,*nodes.rotate_clockwise,0);
    nodes.rotate_clockwise->subscribe(0,*nodes.camera_record,0);
    nodes.rotate_clockwise->subscribe(0,*nodes.center_crop_resize,0);
    nodes.center_crop_resize->subscribe(0,*nodes.inference,0);
    nodes.center_crop_resize->subscribe(0,*nodes.display,0);
    nodes.inference->subscribe(0,*nodes.ml_out,0);
    nodes.inference->subscribe(1,*nodes.ml_result,0);
    nodes.inference->subscribe(2,*nodes.ml_raw_output,0);
    nodes.inference->subscribe(1,*nodes.display,1);
    nodes.display->subscribe(0,*nodes.clock,0);

    initError = CG_SUCCESS;
    initError = nodes.camera->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.camera_record->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.center_crop_resize->init();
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

    initError = nodes.ml_out->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.ml_raw_output->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.ml_result->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.rotate_clockwise->init();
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
    if (nodes.camera_record!=NULL)
    {
        delete nodes.camera_record;
        nodes.camera_record = nullptr;
    }
    if (nodes.center_crop_resize!=NULL)
    {
        delete nodes.center_crop_resize;
        nodes.center_crop_resize = nullptr;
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
    if (nodes.rotate_clockwise!=NULL)
    {
        delete nodes.rotate_clockwise;
        nodes.rotate_clockwise = nullptr;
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
