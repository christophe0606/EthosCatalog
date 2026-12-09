// Copyright 2026 Arm Limited and/or its affiliates.
// SPDX-License-Identifier: Apache-2.0
/*

Generated with CMSIS-Stream python scripts.
The generated code is not covered by CMSIS-Stream license.

The support classes and code are covered by CMSIS-Stream license.

*/


#include <cstdint>
#include "retinaface_sds_config.hpp"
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
static uint8_t schedule[5]=
{
0,4,3,1,2,
};

/*

Internal ID identification for the nodes

*/
#define CAPTURE_INTERNAL_ID 0
#define DECODE_INTERNAL_ID 1
#define DISPLAY_INTERNAL_ID 2
#define INFERENCE_INTERNAL_ID 3
#define PREPROCESS_INTERNAL_ID 4
#define SDS_INTERNAL_ID 5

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
#define FIFOSIZE0 1
#define FIFOSIZE1 1
#define FIFOSIZE2 1
#define FIFOSIZE3 1

#define BUFFERSIZE0 20
CG_BEFORE_BUFFER
uint8_t stream_app_buf0[BUFFERSIZE0]={0};

#define BUFFERSIZE1 16
CG_BEFORE_BUFFER
uint8_t stream_app_buf1[BUFFERSIZE1]={0};


typedef struct {
FIFO<RetinaFaceFrame,FIFOSIZE0,1,0> *fifo0;
FIFO<RetinaFaceFrame,FIFOSIZE1,1,0> *fifo1;
FIFO<RetinaFacePrediction,FIFOSIZE2,1,0> *fifo2;
FIFO<RetinaFaceDetection,FIFOSIZE3,1,0> *fifo3;
} fifos_t;

typedef struct {
    SdsPictureToDataflow<RetinaFaceFrame,1> *capture;
    Decode<RetinaFacePrediction,1,RetinaFaceDetection,1> *decode;
    Display<RetinaFaceDetection,1> *display;
    Inference<RetinaFaceFrame,1,RetinaFacePrediction,1> *inference;
    Preprocess<RetinaFaceFrame,1,RetinaFaceFrame,1> *preprocess;
    SdsPictureSource *sds;
} nodes_t;


static fifos_t fifos={0};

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
    fifos.fifo0 = new (std::nothrow) FIFO<RetinaFaceFrame,FIFOSIZE0,1,0>(stream_app_buf1);
    if (fifos.fifo0==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    fifos.fifo1 = new (std::nothrow) FIFO<RetinaFaceFrame,FIFOSIZE1,1,0>(stream_app_buf0);
    if (fifos.fifo1==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    fifos.fifo2 = new (std::nothrow) FIFO<RetinaFacePrediction,FIFOSIZE2,1,0>(stream_app_buf1);
    if (fifos.fifo2==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    fifos.fifo3 = new (std::nothrow) FIFO<RetinaFaceDetection,FIFOSIZE3,1,0>(stream_app_buf0);
    if (fifos.fifo3==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    CG_BEFORE_NODE_INIT;
    cg_status initError;

    nodes.capture = new (std::nothrow) SdsPictureToDataflow<RetinaFaceFrame,1>(*(fifos.fifo0),evtQueue,params->capture);
    if (nodes.capture==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_CAPTURE_ID]=createStreamNode(*nodes.capture);
    nodes.capture->setID(STREAM_APP_CAPTURE_ID);

    nodes.decode = new (std::nothrow) Decode<RetinaFacePrediction,1,RetinaFaceDetection,1>(*(fifos.fifo2),*(fifos.fifo3));
    if (nodes.decode==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DECODE_ID]=createStreamNode(*nodes.decode);
    nodes.decode->setID(STREAM_APP_DECODE_ID);

    nodes.display = new (std::nothrow) Display<RetinaFaceDetection,1>(*(fifos.fifo3),params->display);
    if (nodes.display==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_DISPLAY_ID]=createStreamNode(*nodes.display);
    nodes.display->setID(STREAM_APP_DISPLAY_ID);

    nodes.inference = new (std::nothrow) Inference<RetinaFaceFrame,1,RetinaFacePrediction,1>(*(fifos.fifo1),*(fifos.fifo2),params->inference);
    if (nodes.inference==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_INFERENCE_ID]=createStreamNode(*nodes.inference);
    nodes.inference->setID(STREAM_APP_INFERENCE_ID);

    nodes.preprocess = new (std::nothrow) Preprocess<RetinaFaceFrame,1,RetinaFaceFrame,1>(*(fifos.fifo0),*(fifos.fifo1),params->preprocess);
    if (nodes.preprocess==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PREPROCESS_ID]=createStreamNode(*nodes.preprocess);
    nodes.preprocess->setID(STREAM_APP_PREPROCESS_ID);

    nodes.sds = new (std::nothrow) SdsPictureSource(evtQueue,retinafaceReplayParams);
    if (nodes.sds==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_SDS_ID]=createStreamNode(*nodes.sds);
    nodes.sds->setID(STREAM_APP_SDS_ID);


/* Subscribe nodes for the event system*/
    nodes.capture->subscribe(0,*nodes.sds,0);
    nodes.sds->subscribe(0,*nodes.capture,0);
    nodes.sds->subscribe(1,*nodes.capture,1);

    initError = CG_SUCCESS;
    initError = nodes.capture->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.decode->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.display->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.inference->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.preprocess->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.sds->init();
    if (initError != CG_SUCCESS)
        return(initError);




    return(CG_SUCCESS);

}

void free_scheduler_app()
{
    if (fifos.fifo0!=NULL)
    {
       delete fifos.fifo0;
       fifos.fifo0 = nullptr;
    }
    if (fifos.fifo1!=NULL)
    {
       delete fifos.fifo1;
       fifos.fifo1 = nullptr;
    }
    if (fifos.fifo2!=NULL)
    {
       delete fifos.fifo2;
       fifos.fifo2 = nullptr;
    }
    if (fifos.fifo3!=NULL)
    {
       delete fifos.fifo3;
       fifos.fifo3 = nullptr;
    }

    if (nodes.capture!=NULL)
    {
        delete nodes.capture;
        nodes.capture = nullptr;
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
    if (nodes.inference!=NULL)
    {
        delete nodes.inference;
        nodes.inference = nullptr;
    }
    if (nodes.preprocess!=NULL)
    {
        delete nodes.preprocess;
        nodes.preprocess = nullptr;
    }
    if (nodes.sds!=NULL)
    {
        delete nodes.sds;
        nodes.sds = nullptr;
    }
}

void reset_fifos_scheduler_app(int all)
{
    if (fifos.fifo0!=NULL)
    {
       fifos.fifo0->reset();
    }
    if (fifos.fifo1!=NULL)
    {
       fifos.fifo1->reset();
    }
    if (fifos.fifo2!=NULL)
    {
       fifos.fifo2->reset();
    }
    if (fifos.fifo3!=NULL)
    {
       fifos.fifo3->reset();
    }
   // Buffers are set to zero too
   if (all)
   {
       std::fill_n(stream_app_buf0, BUFFERSIZE0, (uint8_t)0);
       std::fill_n(stream_app_buf1, BUFFERSIZE1, (uint8_t)0);
   }
}


CG_BEFORE_SCHEDULER_FUNCTION
uint32_t scheduler_app(int *error)
{
    int cgStaticError=0;
    uint32_t nbSchedule=0;






    /* Run several schedule iterations */
    CG_BEFORE_SCHEDULE;
    while(cgStaticError==0)
    {
        /* Run a schedule iteration */
        CG_BEFORE_ITERATION;
        unsigned long id=0;
        for(; id < 5; id++)
        {
            CG_BEFORE_NODE_EXECUTION(schedule[id]);
            switch(schedule[id])
            {
                case 0:
                {

                   cgStaticError = nodes.capture->run();
                }
                break;

                case 1:
                {

                   cgStaticError = nodes.decode->run();
                }
                break;

                case 2:
                {

                   cgStaticError = nodes.display->run();
                }
                break;

                case 3:
                {

                   cgStaticError = nodes.inference->run();
                }
                break;

                case 4:
                {

                   cgStaticError = nodes.preprocess->run();
                }
                break;

                default:
                break;
            }
            CG_AFTER_NODE_EXECUTION(schedule[id]);
                        CHECKERROR;
        }
       CG_AFTER_ITERATION;
       nbSchedule++;
    }
errorHandling:
    CG_AFTER_SCHEDULE;
    *error=cgStaticError;
    return(nbSchedule);

}
