#pragma once

// Optional Linux receive timestamps on the video socket alone. Preserve the
// normal recv path if the platform requires poll or lacks ancillary timestamps.
#if defined(__linux__) && defined(SO_TIMESTAMP)
#include <errno.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <string.h>
static inline void lab_socket_enable(int fd, bool polling) {
    int on=1;
    if (!ml_rx.stamp_requested || polling ||
        setsockopt(fd,SOL_SOCKET,SO_TIMESTAMP,&on,sizeof(on))!=0) return;
    ml_rx.stamping=true;
#ifdef SO_RXQ_OVFL
    ml_rx.track_drops=setsockopt(fd,SOL_SOCKET,SO_RXQ_OVFL,&on,sizeof(on))==0;
#endif
}

static inline int lab_video_read(int fd,char *buf,int size,bool polling) {
    if (!ml_rx.stamping) return recvUdpSocket(fd,buf,size,polling);
    union {
        struct cmsghdr align;
        unsigned char data[CMSG_SPACE(sizeof(struct timeval))+CMSG_SPACE(sizeof(unsigned))];
    } control;
    struct iovec vec={.iov_base=buf,.iov_len=(size_t)size};
    struct msghdr msg={.msg_iov=&vec,.msg_iovlen=1,.msg_control=control.data};
    int n;
    do {
        msg.msg_controllen=sizeof(control.data);
        n=(int)recvmsg(fd,&msg,0);
    } while (n<0 && errno==ECONNREFUSED);
    if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR || errno==ETIMEDOUT)) return 0;
    if (n<=0 || (msg.msg_flags&MSG_CTRUNC)) return n;

    for (struct cmsghdr *h=CMSG_FIRSTHDR(&msg); h; h=CMSG_NXTHDR(&msg,h)) {
        if (h->cmsg_level!=SOL_SOCKET) continue;
        if (h->cmsg_type==SO_TIMESTAMP && h->cmsg_len>=CMSG_LEN(sizeof(struct timeval))) {
            struct timeval tv,now;
            memcpy(&tv,CMSG_DATA(h),sizeof(tv));
            if (!gettimeofday(&now,NULL)) {
                uint64_t stamp=(uint64_t)tv.tv_sec*1000000+tv.tv_usec;
                uint64_t read_at=(uint64_t)now.tv_sec*1000000+now.tv_usec;
                lab_kernel_stamp(&ml_rx,stamp,read_at);
            }
        }
#ifdef SO_RXQ_OVFL
        if (ml_rx.track_drops && h->cmsg_type==SO_RXQ_OVFL && h->cmsg_len>=CMSG_LEN(sizeof(unsigned))) {
            unsigned total;
            memcpy(&total,CMSG_DATA(h),sizeof(total));
            lab_socket_drops(&ml_rx,total);
        }
#endif
    }
    return n;
}
#else
#define lab_socket_enable(fd,polling) ((void)0)
#define lab_video_read recvUdpSocket
#endif
