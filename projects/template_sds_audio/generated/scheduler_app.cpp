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
static uint8_t schedule[3]=
{
1,0,2,
};

/*

Internal ID identification for the nodes

*/
#define REMOVE_DC_INTERNAL_ID 0
#define REPLAY_INTERNAL_ID 1
#define SEND_INTERNAL_ID 2
#define IDENTITY_INTERNAL_ID 3
#define LCD_INTERNAL_ID 4
#define NETWORK_INTERNAL_ID 5
#define RECORD_INTERNAL_ID 6



/***********

Node identification

************/
static CStreamNode identifiedNodes[STREAM_APP_NB_IDENTIFIED_NODES]={0};

CG_BEFORE_FIFO_BUFFERS
/***********

FIFO buffers

************/
#define FIFOSIZE0 80
#define FIFOSIZE1 80

#define BUFFERSIZE0 160
CG_BEFORE_BUFFER
uint8_t stream_app_buf0[BUFFERSIZE0]={0};

#define BUFFERSIZE1 160
CG_BEFORE_BUFFER
uint8_t stream_app_buf1[BUFFERSIZE1]={0};


typedef struct {
FIFO<int16_t,FIFOSIZE0,1,0> *fifo0;
FIFO<int16_t,FIFOSIZE1,1,0> *fifo1;
} fifos_t;

typedef struct {
    AudioDcRemoval<int16_t,80,int16_t,80> *remove_dc;
    SdsSource<int16_t,80> *replay;
    SendToNode<int16_t,80> *send;
    AudioIdentity *identity;
    PlaybackLCD *lcd;
    EthosInversion *network;
    SdsEventSink *record;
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
    fifos.fifo1 = new (std::nothrow) FIFO<int16_t,FIFOSIZE1,1,0>(stream_app_buf1);
    if (fifos.fifo1==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }

    CG_BEFORE_NODE_INIT;
    cg_status initError;

    nodes.remove_dc = new (std::nothrow) AudioDcRemoval<int16_t,80,int16_t,80>(*(fifos.fifo0),*(fifos.fifo1),params->remove_dc);
    if (nodes.remove_dc==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_REMOVE_DC_ID]=createStreamNode(*nodes.remove_dc);
    nodes.remove_dc->setID(STREAM_APP_REMOVE_DC_ID);

    nodes.replay = new (std::nothrow) SdsSource<int16_t,80>(*(fifos.fifo0),params->replay);
    if (nodes.replay==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_REPLAY_ID]=createStreamNode(*nodes.replay);
    nodes.replay->setID(STREAM_APP_REPLAY_ID);

    nodes.send = new (std::nothrow) SendToNode<int16_t,80>(*(fifos.fifo1),evtQueue,params->send);
    if (nodes.send==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_SEND_ID]=createStreamNode(*nodes.send);
    nodes.send->setID(STREAM_APP_SEND_ID);

    nodes.identity = new (std::nothrow) AudioIdentity(evtQueue,params->identity);
    if (nodes.identity==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_IDENTITY_ID]=createStreamNode(*nodes.identity);
    nodes.identity->setID(STREAM_APP_IDENTITY_ID);

    nodes.lcd = new (std::nothrow) PlaybackLCD(params->lcd);
    if (nodes.lcd==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_LCD_ID]=createStreamNode(*nodes.lcd);
    nodes.lcd->setID(STREAM_APP_LCD_ID);

    nodes.network = new (std::nothrow) EthosInversion(evtQueue,params->network);
    if (nodes.network==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }
    identifiedNodes[STREAM_APP_NETWORK_ID]=createStreamNode(*nodes.network);
    nodes.network->setID(STREAM_APP_NETWORK_ID);

    nodes.record = new (std::nothrow) SdsEventSink(evtQueue,params->record);
    if (nodes.record==NULL)
    {
        return(CG_MEMORY_ALLOCATION_FAILURE);
    }


/* Subscribe nodes for the event system*/
    nodes.send->subscribe(0,*nodes.network,0);
    nodes.network->subscribe(0,*nodes.identity,0);
    nodes.identity->subscribe(0,*nodes.record,0);
    nodes.identity->subscribe(0,*nodes.lcd,0);
    nodes.record->subscribe(0,*nodes.send,0);

    initError = CG_SUCCESS;
    initError = nodes.remove_dc->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.replay->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.send->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.identity->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.lcd->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.network->init();
    if (initError != CG_SUCCESS)
        return(initError);

    initError = nodes.record->init();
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

    if (nodes.remove_dc!=NULL)
    {
        delete nodes.remove_dc;
        nodes.remove_dc = nullptr;
    }
    if (nodes.replay!=NULL)
    {
        delete nodes.replay;
        nodes.replay = nullptr;
    }
    if (nodes.send!=NULL)
    {
        delete nodes.send;
        nodes.send = nullptr;
    }
    if (nodes.identity!=NULL)
    {
        delete nodes.identity;
        nodes.identity = nullptr;
    }
    if (nodes.lcd!=NULL)
    {
        delete nodes.lcd;
        nodes.lcd = nullptr;
    }
    if (nodes.network!=NULL)
    {
        delete nodes.network;
        nodes.network = nullptr;
    }
    if (nodes.record!=NULL)
    {
        delete nodes.record;
        nodes.record = nullptr;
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
        for(; id < 3; id++)
        {
            CG_BEFORE_NODE_EXECUTION(schedule[id]);
            switch(schedule[id])
            {
                case 0:
                {

                   cgStaticError = nodes.remove_dc->run();
                }
                break;

                case 1:
                {

                   cgStaticError = nodes.replay->run();
                }
                break;

                case 2:
                {

                   cgStaticError = nodes.send->run();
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
