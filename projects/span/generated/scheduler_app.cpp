// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "span_app_config.hpp"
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
#define LCD_INTERNAL_ID 0
#define RECORD_INTERNAL_ID 1
#define REPLAY_INTERNAL_ID 2
#define STITCH_INTERNAL_ID 3
#define TILES_INTERNAL_ID 4
#define UPSCALE_INTERNAL_ID 5

/* Initialize the selectors global IDs in each class */
std::array<uint16_t,1> SpanDisplay::selectors = {SEL_PICTURE_ID};
std::array<uint16_t,4> SdsPictureSource::selectors = {SEL_PICTURE_ID, SEL_PICTUREEND_ID, SEL_PICTUREERROR_ID, SEL_PICTUREDROPPED_ID};
std::array<uint16_t,3> SpanStitch::selectors = {SEL_TILERESULT_ID, SEL_PICTURE_ID, SEL_NEXTTILE_ID};
std::array<uint16_t,6> SpanTiles::selectors = {SEL_PICTURE_ID, SEL_PICTUREEND_ID, SEL_PICTUREERROR_ID, SEL_PICTUREDROPPED_ID, SEL_NEXTTILE_ID, SEL_TILE_ID};
std::array<uint16_t,2> SpanUpscale::selectors = {SEL_TILE_ID, SEL_TILERESULT_ID};


/***********

Node identification

************/
static CStreamNode identifiedNodes[STREAM_APP_NB_IDENTIFIED_NODES]={0};

CG_BEFORE_FIFO_BUFFERS
/***********

FIFO buffers

************/



typedef struct {
    SpanDisplay *lcd;
    SdsEventSink *record;
    SdsPictureSource *replay;
    SpanStitch *stitch;
    SpanTiles *tiles;
    SpanUpscale *upscale;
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

    nodes.lcd = new (std::nothrow) SpanDisplay(params->lcd);
    if (nodes.lcd==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_LCD_ID]=createStreamNode(*nodes.lcd);
    nodes.lcd->setID(STREAM_APP_LCD_ID);

    nodes.record = new (std::nothrow) SdsEventSink(spanRecordParams);
    if (nodes.record==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_RECORD_ID]=createStreamNode(*nodes.record);
    nodes.record->setID(STREAM_APP_RECORD_ID);

    nodes.replay = new (std::nothrow) SdsPictureSource(evtQueue,spanReplayParams);
    if (nodes.replay==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_REPLAY_ID]=createStreamNode(*nodes.replay);
    nodes.replay->setID(STREAM_APP_REPLAY_ID);

    nodes.stitch = new (std::nothrow) SpanStitch(evtQueue,params->stitch);
    if (nodes.stitch==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_STITCH_ID]=createStreamNode(*nodes.stitch);
    nodes.stitch->setID(STREAM_APP_STITCH_ID);

    nodes.tiles = new (std::nothrow) SpanTiles(evtQueue,params->tiles);
    if (nodes.tiles==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_TILES_ID]=createStreamNode(*nodes.tiles);
    nodes.tiles->setID(STREAM_APP_TILES_ID);

    nodes.upscale = new (std::nothrow) SpanUpscale(evtQueue,params->upscale);
    if (nodes.upscale==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_UPSCALE_ID]=createStreamNode(*nodes.upscale);
    nodes.upscale->setID(STREAM_APP_UPSCALE_ID);


/* Subscribe nodes for the event system*/
    nodes.replay->subscribe(0,*nodes.tiles,0);
    nodes.replay->subscribe(1,*nodes.tiles,1);
    nodes.tiles->subscribe(0,*nodes.upscale,0);
    nodes.upscale->subscribe(0,*nodes.stitch,0);
    nodes.stitch->subscribe(0,*nodes.record,0);
    nodes.stitch->subscribe(0,*nodes.lcd,0);
    nodes.stitch->subscribe(1,*nodes.tiles,2);

    initError = CG_SUCCESS;
    initError = nodes.lcd->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.record->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.replay->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.stitch->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.tiles->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.upscale->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{

    if (nodes.lcd!=NULL)
    {
        delete nodes.lcd;
        nodes.lcd = nullptr;
    }
    if (nodes.record!=NULL)
    {
        delete nodes.record;
        nodes.record = nullptr;
    }
    if (nodes.replay!=NULL)
    {
        delete nodes.replay;
        nodes.replay = nullptr;
    }
    if (nodes.stitch!=NULL)
    {
        delete nodes.stitch;
        nodes.stitch = nullptr;
    }
    if (nodes.tiles!=NULL)
    {
        delete nodes.tiles;
        nodes.tiles = nullptr;
    }
    if (nodes.upscale!=NULL)
    {
        delete nodes.upscale;
        nodes.upscale = nullptr;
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
