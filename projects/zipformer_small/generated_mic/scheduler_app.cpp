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
static uint8_t schedule[2]=
{
1,0,
};

/*

Internal ID identification for the nodes

*/
#define LOG_MEL_INTERNAL_ID 0
#define MICROPHONE_INTERNAL_ID 1
#define ENCODER_INTERNAL_ID 2
#define GREEDY_DECODE_INTERNAL_ID 3
#define JOINER_INTERNAL_ID 4
#define LCD_INTERNAL_ID 5
#define PREDICTOR_INTERNAL_ID 6

/* Initialize the selectors global IDs in each class */
template<>
std::array<uint16_t,7> FeatureSender<int16_t,160>::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};
std::array<uint16_t,7> StreamingEncoder::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};
std::array<uint16_t,7> TransducerDecoder::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};
std::array<uint16_t,7> TransducerJoiner::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};
std::array<uint16_t,7> TranscriptLCD::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};
std::array<uint16_t,7> StatelessPredictor::selectors = {SEL_ASR_WINDOW_ID, SEL_ASR_ENCODED_ID, SEL_ASR_TOKENS_ID, SEL_ASR_COMPLETE_ID, SEL_ASR_PREDICT_ID, SEL_ASR_JOIN_ID, SEL_ASR_DRAIN_ID};


/***********

Node identification

************/
static CStreamNode identifiedNodes[STREAM_APP_NB_IDENTIFIED_NODES]={0};

CG_BEFORE_FIFO_BUFFERS
/***********

FIFO buffers

************/
#define FIFOSIZE0 160

#define BUFFERSIZE0 320
CG_BEFORE_BUFFER
uint8_t stream_app_buf0[BUFFERSIZE0]={0};


typedef struct {
FIFO<int16_t,FIFOSIZE0,1,0> *fifo0;
} fifos_t;

typedef struct {
    FeatureSender<int16_t,160> *log_mel;
    Capture<int16_t,160> *microphone;
    StreamingEncoder *encoder;
    TransducerDecoder *greedy_decode;
    TransducerJoiner *joiner;
    TranscriptLCD *lcd;
    StatelessPredictor *predictor;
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
    fifos.fifo0 = new (std::nothrow) FIFO<int16_t,FIFOSIZE0,1,0>(stream_app_buf0);
    if (fifos.fifo0==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    CG_BEFORE_NODE_INIT;
    cg_status initError;

    nodes.log_mel = new (std::nothrow) FeatureSender<int16_t,160>(*(fifos.fifo0),evtQueue,params->log_mel);
    if (nodes.log_mel==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_LOG_MEL_ID]=createStreamNode(*nodes.log_mel);
    nodes.log_mel->setID(STREAM_APP_LOG_MEL_ID);

    nodes.microphone = new (std::nothrow) Capture<int16_t,160>(*(fifos.fifo0),params->microphone);
    if (nodes.microphone==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_MICROPHONE_ID]=createStreamNode(*nodes.microphone);
    nodes.microphone->setID(STREAM_APP_MICROPHONE_ID);

    nodes.encoder = new (std::nothrow) StreamingEncoder(evtQueue,params->encoder);
    if (nodes.encoder==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_ENCODER_ID]=createStreamNode(*nodes.encoder);
    nodes.encoder->setID(STREAM_APP_ENCODER_ID);

    nodes.greedy_decode = new (std::nothrow) TransducerDecoder(evtQueue,params->greedy_decode);
    if (nodes.greedy_decode==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_GREEDY_DECODE_ID]=createStreamNode(*nodes.greedy_decode);
    nodes.greedy_decode->setID(STREAM_APP_GREEDY_DECODE_ID);

    nodes.joiner = new (std::nothrow) TransducerJoiner(params->joiner);
    if (nodes.joiner==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_JOINER_ID]=createStreamNode(*nodes.joiner);
    nodes.joiner->setID(STREAM_APP_JOINER_ID);

    nodes.lcd = new (std::nothrow) TranscriptLCD(params->lcd);
    if (nodes.lcd==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_LCD_ID]=createStreamNode(*nodes.lcd);
    nodes.lcd->setID(STREAM_APP_LCD_ID);

    nodes.predictor = new (std::nothrow) StatelessPredictor(params->predictor);
    if (nodes.predictor==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_PREDICTOR_ID]=createStreamNode(*nodes.predictor);
    nodes.predictor->setID(STREAM_APP_PREDICTOR_ID);


/* Subscribe nodes for the event system*/
    nodes.log_mel->subscribe(0,*nodes.encoder,0);
    nodes.encoder->subscribe(0,*nodes.greedy_decode,0);
    nodes.greedy_decode->subscribe(0,*nodes.lcd,0);
    nodes.greedy_decode->subscribe(1,*nodes.log_mel,0);
    nodes.greedy_decode->subscribe(2,*nodes.predictor,0);
    nodes.greedy_decode->subscribe(2,*nodes.joiner,0);
    nodes.log_mel->subscribe(1,*nodes.lcd,1);

    initError = CG_SUCCESS;
    initError = nodes.log_mel->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.microphone->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.encoder->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.greedy_decode->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.joiner->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.lcd->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.predictor->init();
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

    if (nodes.log_mel!=NULL)
    {
        delete nodes.log_mel;
        nodes.log_mel = nullptr;
    }
    if (nodes.microphone!=NULL)
    {
        delete nodes.microphone;
        nodes.microphone = nullptr;
    }
    if (nodes.encoder!=NULL)
    {
        delete nodes.encoder;
        nodes.encoder = nullptr;
    }
    if (nodes.greedy_decode!=NULL)
    {
        delete nodes.greedy_decode;
        nodes.greedy_decode = nullptr;
    }
    if (nodes.joiner!=NULL)
    {
        delete nodes.joiner;
        nodes.joiner = nullptr;
    }
    if (nodes.lcd!=NULL)
    {
        delete nodes.lcd;
        nodes.lcd = nullptr;
    }
    if (nodes.predictor!=NULL)
    {
        delete nodes.predictor;
        nodes.predictor = nullptr;
    }
}

void reset_fifos_scheduler_app(int all)
{
    if (fifos.fifo0!=NULL)
    {
       fifos.fifo0->reset();
    }
   // Buffers are set to zero too
   if (all)
   {
       std::fill_n(stream_app_buf0, BUFFERSIZE0, (uint8_t)0);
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
        for(; id < 2; id++)
        {
            CG_BEFORE_NODE_EXECUTION(schedule[id]);
            switch(schedule[id])
            {
                case 0:
                {

                   cgStaticError = nodes.log_mel->run();
                }
                break;

                case 1:
                {

                   cgStaticError = nodes.microphone->run();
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
