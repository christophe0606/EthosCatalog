// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "app_config.hpp"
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
#define BOXES_INTERNAL_ID 0
#define CAPTURE_INTERNAL_ID 1
#define CLOCK_INTERNAL_ID 2
#define DETECT_INTERNAL_ID 3
#define DISPLAY_INTERNAL_ID 4
#define LINES_INTERNAL_ID 5
#define PACK_INTERNAL_ID 6
#define PLAYBACK_STOP_INTERNAL_ID 7
#define RECOGNIZE_INTERNAL_ID 8
#define RECORD_INTERNAL_ID 9
#define RECORD_IMAGE_INTERNAL_ID 10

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
    OcriaBoxes *boxes;
    SdsPictureSource *capture;
    ImageFrameClock *clock;
    OcriaMethod *detect;
    OcriaDisplay *display;
    OcriaLines *lines;
    OcriaPack *pack;
    SdsPicturePlaybackStop *playback_stop;
    OcriaMethod *recognize;
    OcriaRecord *record;
    SdsPictureSink *record_image;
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

    nodes.boxes = new (std::nothrow) OcriaBoxes(evtQueue,params->boxes);
    if (nodes.boxes==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_BOXES_ID]=createStreamNode(*nodes.boxes);
    nodes.boxes->setID(STREAM_APP_BOXES_ID);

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

    nodes.detect = new (std::nothrow) OcriaMethod(evtQueue,params->detect);
    if (nodes.detect==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DETECT_ID]=createStreamNode(*nodes.detect);
    nodes.detect->setID(STREAM_APP_DETECT_ID);

    nodes.display = new (std::nothrow) OcriaDisplay(evtQueue,params->display);
    if (nodes.display==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DISPLAY_ID]=createStreamNode(*nodes.display);
    nodes.display->setID(STREAM_APP_DISPLAY_ID);

    nodes.lines = new (std::nothrow) OcriaLines(evtQueue,params->lines);
    if (nodes.lines==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_LINES_ID]=createStreamNode(*nodes.lines);
    nodes.lines->setID(STREAM_APP_LINES_ID);

    nodes.pack = new (std::nothrow) OcriaPack(evtQueue,params->pack);
    if (nodes.pack==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PACK_ID]=createStreamNode(*nodes.pack);
    nodes.pack->setID(STREAM_APP_PACK_ID);

    nodes.playback_stop = new (std::nothrow) SdsPicturePlaybackStop(params->playback_stop);
    if (nodes.playback_stop==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PLAYBACK_STOP_ID]=createStreamNode(*nodes.playback_stop);
    nodes.playback_stop->setID(STREAM_APP_PLAYBACK_STOP_ID);

    nodes.recognize = new (std::nothrow) OcriaMethod(evtQueue,params->recognize);
    if (nodes.recognize==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_RECOGNIZE_ID]=createStreamNode(*nodes.recognize);
    nodes.recognize->setID(STREAM_APP_RECOGNIZE_ID);

    nodes.record = new (std::nothrow) OcriaRecord(evtQueue,params->record);
    if (nodes.record==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    nodes.record_image = new (std::nothrow) SdsPictureSink(evtQueue,params->record_image);
    if (nodes.record_image==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }


/* Subscribe nodes for the event system*/
    nodes.clock->subscribe(0,*nodes.capture,0);
    nodes.capture->subscribe(1,*nodes.playback_stop,0);
    nodes.capture->subscribe(0,*nodes.pack,0);
    nodes.pack->subscribe(0,*nodes.detect,0);
    nodes.detect->subscribe(0,*nodes.boxes,0);
    nodes.boxes->subscribe(0,*nodes.pack,1);
    nodes.boxes->subscribe(1,*nodes.lines,0);
    nodes.lines->subscribe(0,*nodes.recognize,0);
    nodes.recognize->subscribe(0,*nodes.lines,1);
    nodes.lines->subscribe(1,*nodes.display,0);
    nodes.display->subscribe(0,*nodes.record_image,0);
    nodes.record_image->subscribe(0,*nodes.display,1);
    nodes.display->subscribe(1,*nodes.record,0);
    nodes.record->subscribe(0,*nodes.clock,0);

    initError = CG_SUCCESS;
    initError = nodes.boxes->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.capture->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.clock->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.detect->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.display->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.lines->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.pack->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.playback_stop->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.recognize->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.record->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.record_image->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{

    if (nodes.boxes!=NULL)
    {
        delete nodes.boxes;
        nodes.boxes = nullptr;
    }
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
    if (nodes.detect!=NULL)
    {
        delete nodes.detect;
        nodes.detect = nullptr;
    }
    if (nodes.display!=NULL)
    {
        delete nodes.display;
        nodes.display = nullptr;
    }
    if (nodes.lines!=NULL)
    {
        delete nodes.lines;
        nodes.lines = nullptr;
    }
    if (nodes.pack!=NULL)
    {
        delete nodes.pack;
        nodes.pack = nullptr;
    }
    if (nodes.playback_stop!=NULL)
    {
        delete nodes.playback_stop;
        nodes.playback_stop = nullptr;
    }
    if (nodes.recognize!=NULL)
    {
        delete nodes.recognize;
        nodes.recognize = nullptr;
    }
    if (nodes.record!=NULL)
    {
        delete nodes.record;
        nodes.record = nullptr;
    }
    if (nodes.record_image!=NULL)
    {
        delete nodes.record_image;
        nodes.record_image = nullptr;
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
