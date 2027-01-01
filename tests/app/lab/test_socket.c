#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "lab_packet.h"

lab_probe_t ml_rx;
static unsigned fallback_calls;
static int recvUdpSocket(int fd,char *buffer,int size,bool polling) {
    (void)polling;
    ++fallback_calls;
    return (int)recv(fd,buffer,size,0);
}
#include "lab_socket.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"Failed socket check %d\n",__LINE__); return 1; } } while (0)

int main(void) {
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    CHECK(fd>=0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t len=sizeof(addr);
    CHECK(!bind(fd,(struct sockaddr *)&addr,len));
    CHECK(!getsockname(fd,(struct sockaddr *)&addr,&len));
    struct timeval timeout={.tv_usec=100000};
    CHECK(!setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)));
    lab_begin_rx(&ml_rx,true);
    lab_socket_enable(fd,false);
    CHECK(!ml_rx.stamping);
    ml_rx.stamp_requested=true;
    lab_socket_enable(fd,true);
    CHECK(!ml_rx.stamping);
    char buffer[32];
    for (unsigned i=0;i<3;i++) {
        if (i==1) lab_socket_enable(fd,false);
        CHECK(sendto(fd,"test",4,0,(struct sockaddr *)&addr,len)==4);
        usleep(2000);
        CHECK(lab_video_read(fd,buffer,sizeof(buffer),false)==4);
        CHECK(!memcmp(buffer,"test",4));
    }
    lab_rx_window_t w=lab_take_rx(&ml_rx);
    if (ml_rx.stamping) {
        CHECK(fallback_calls==1 && w.stamps==2 && w.kernel_gap && w.read_lag);
        CHECK(lab_video_read(fd,buffer,sizeof(buffer),false)==0);
    } else CHECK(fallback_calls==3 && !w.stamps);
    CHECK(!w.overflows && !close(fd));
    printf("PASS loopback stamps=%u drops_supported=%u\n",w.stamps,(unsigned)w.overflow_supported);
    return 0;
}
