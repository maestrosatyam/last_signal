/* QNX 8 target-only spike: a self-addressed native pulse. Not a latency benchmark. */
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <stdio.h>
#include <stdlib.h>
int main(void){
 int ch=ChannelCreate(_NTO_CHF_PRIVATE);
 if(ch<0){perror("ChannelCreate");return EXIT_FAILURE;}
 int co=ConnectAttach(ND_LOCAL_NODE,0,ch,_NTO_SIDE_CHANNEL,0);
 if(co<0){perror("ConnectAttach");ChannelDestroy(ch);return EXIT_FAILURE;}
 struct _pulse p;
 int code=_PULSE_CODE_MINAVAIL;
 int ok=MsgSendPulse(co,-1,code,17)==0 &&
        MsgReceivePulse(ch,&p,sizeof p,NULL)==0 &&
        p.code==code && p.value.sival_int==17;
 ConnectDetach(co); ChannelDestroy(ch);
 puts(ok?"QNX pulse round-trip PASS":"QNX pulse round-trip FAIL");
 return ok?EXIT_SUCCESS:EXIT_FAILURE;
}
